/***************************************************************************
 * SeisComP duration-amplitude moment-magnitude plugin (mwpd)              *
 *                                                                         *
 * Amplitude processor. From the raw vertical window it reproduces two     *
 * Early-est streams:                                                      *
 *   1. BRB-HP displacement: counts/gain -> velocity, Butterworth high-    *
 *      passed at highpassCorner (0.005 Hz), single-integrated to          *
 *      displacement; the running double integral is accumulated into     *
 *      separate positive- and negative-displacement lobes                 *
 *      (int_int_sum_pos/neg).                                             *
 *   2. HF envelope: raw band-passed 1-5 Hz, squared, causal-boxcar-       *
 *      smoothed (10 s trailing window, as Early-est); its                 *
 *      peak/level (90/80/50/20 %) crossings give the source duration T0.   *
 * The emitted amplitude is the displacement integral at T0 (nm*s); T0 is   *
 * carried as the amplitude "period".                                       *
 *                                                                         *
 * Failure status values (shown e.g. in scolv as "error (N)"), set only    *
 * once the full signalEnd window has been processed:                      *
 *   Error 10  not enough data around the pick                             *
 *   Error 11  T0 not resolved: HF envelope not below 20 % of peak before  *
 *             the T0 search ended                                         *
 *   Error 12  displacement integral over T0 is not positive               *
 *   Error 13  integration window shorter than one sample                  *
 * A sampling rate with hfFmax >= Nyquist fails at once with status        *
 * InvalidSamplingFreq (value = sampling rate).                            *
 *                                                                         *
 * Ports timedomain_processing.c (mwpd + T0 loops) and                     *
 * timedomain_processing_data.c (calculate_Raw_Mwpd_Mag, calculate_duration).*
 *                                                                         *
 * GNU Affero General Public License Usage - see LICENSE.                  *
 ***************************************************************************/


#define SEISCOMP_COMPONENT Mwpd

#include <seiscomp/logging/log.h>
#include <seiscomp/math/filter/butterworth.h>
#include <seiscomp/datamodel/origin.h>
#include <seiscomp/datamodel/sensorlocation.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <vector>

#include "mwpd.h"


using namespace Seiscomp::Math::Filtering::IIR;


namespace Seiscomp {
namespace Magnitudes {
namespace Mwpd {


namespace {

// Values of the terminal Error status (see the file header). They are distinct
// from the base class codes (1-3, 541-544) so that a failure can be traced to
// its cause.
enum FailureCode {
	FailNoData       = 10,
	FailT0Unresolved = 11,
	FailNoIntegral   = 12,
	FailNoWindow     = 13
};

// Causal boxcar smoothing of the T50 envelope, as Early-est's
// applyBoxcarSmoothing() with memory (timedomain_processes.c): each output is
// the mean of the samples [i - 2*halfWidth, i], i.e. it uses only data up to
// the current sample. This matters for the T0 noise reference, the envelope at
// the pick, which must contain only pre-P data. At the start of the buffer the
// window shrinks to the available samples.
void boxcarSmooth(std::vector<double> &x, int halfWidth) {
	if ( halfWidth < 1 || x.size() < 2 ) {
		return;
	}
	const int n = static_cast<int>(x.size());

	// Prefix sums for an O(n) moving average.
	std::vector<double> pre(n + 1, 0.0);
	for ( int i = 0; i < n; ++i ) {
		pre[i + 1] = pre[i] + x[i];
	}

	std::vector<double> out(n);
	for ( int i = 0; i < n; ++i ) {
		const int a = std::max(0, i - 2 * halfWidth);
		out[i] = (pre[i + 1] - pre[a]) / (i - a + 1);
	}
	x.swap(out);
}

// Source-duration estimate from the level-crossing indices (relative to the
// pick, in samples). Ports calculate_duration().
double durationFromLevels(int idx90, int idx80, int idx50, int idx20,
                          double dt, double floorSec) {
	const double t9 = idx90 * dt;
	const double t8 = idx80 * dt;
	const double t5 = idx50 * dt;
	const double t2 = idx20 * dt;

	const double durEstimate = (t5 + t8) / 2.0;
	double factor = (durEstimate - 20.0) / 40.0;   // 0->1 for 20->60 s
	if ( factor < 0.0 ) {
		factor = 0.0;
	}
	else if ( factor > 1.0 ) {
		factor = 1.0;
	}

	double duration = t9 * (1.0 - factor) + t2 * factor;
	if ( duration < floorSec ) {
		duration = floorSec;
	}
	return duration;
}

// Amplitude processor (registered as "Mwpd"). Vertical broadband only. From the
// raw window it builds (a) the BRB-HP displacement and its running integral,
// separated into positive/negative displacement lobes, and (b) the high-frequency
// envelope from which the source duration T0 is estimated. Emits the displacement
// integral over T0 (nm*s) and carries T0 as the amplitude "period". Kept in this
// anonymous namespace: it self-registers below and is not used anywhere else.
class AmplitudeProcessor_Mwpd : public Processing::AmplitudeProcessor {
	public:
		AmplitudeProcessor_Mwpd();

	public:
		bool setup(const Processing::Settings &settings) override;
		const DoubleArray *processedData(Component comp) const override;

	protected:
		bool computeAmplitude(const DoubleArray &data,
		                      size_t i1, size_t i2,
		                      size_t si1, size_t si2,
		                      double offset,
		                      AmplitudeIndex *dt,
		                      AmplitudeValue *amplitude,
		                      double *period, double *snr) override;

	private:
		void applyConfig();
		//! Theoretical S-P time [s] at the current source/receiver, or -1.
		double computeSPSeconds() const;
		//! Gives up on this station when the full window has been processed
		//! (sets the terminal Error status @p code and logs @p reason);
		//! otherwise just keeps waiting for more data. Always returns false.
		bool fail(bool windowFull, FailureCode code, const char *reason);

	private:
		MwpdConfig _cfg;
		DoubleArray _processedData;
		Seiscomp::TravelTimeTableInterfacePtr _ttt;
		//! Integration/T0-search cap [s], cached from the configured signalEnd.
		double _maxDur = MWPD_DEFAULT_MAX_DUR;
};


REGISTER_AMPLITUDEPROCESSOR(AmplitudeProcessor_Mwpd, MWPD_TYPE);


AmplitudeProcessor_Mwpd::AmplitudeProcessor_Mwpd()
: Processing::AmplitudeProcessor(MWPD_TYPE) {
	setUsedComponent(Vertical);
	setUnit(MWPD_AMP_UNIT);
	// Teleseismic default distance range; the standard amplitudes.Mwpd.minDist/
	// maxDist settings (read by AmplitudeProcessor::setup) override it.
	setMinDist(MWPD_DEFAULT_MIN_DIST);
	setMaxDist(MWPD_DEFAULT_MAX_DIST);
	// signalEnd is the integration / T0-search cap and is user-configurable via
	// the standard amplitudes.Mwpd.signalEnd key. Set the Mwpd default here (base
	// setup() overrides it when configured); applyConfig() does not touch it, so
	// the configured value wins.
	setSignalEnd(MWPD_DEFAULT_MAX_DUR);
	// Mwpd is a duration amplitude: it must observe the streaming data to detect
	// when the source stops (T0) and can only integrate up to that point. That
	// requires progressive evaluation -- with updates disabled the base calls
	// computeAmplitude only once the full signalEnd window has streamed (~20 min),
	// so the value would never finalize at T0. Enable updates so computeAmplitude
	// runs as data arrives; it returns InProgress until T0 resolves and emits the
	// amplitude exactly once, so no intermediate amplitudes reach the messaging.
	setUpdateEnabled(true);
	applyConfig();
}


void AmplitudeProcessor_Mwpd::applyConfig() {
	// Integration runs from the pick (signalStart=0) to signalEnd; the noise
	// window sits analysisPreP before the pick. signalEnd is left as configured
	// (default MWPD_DEFAULT_MAX_DUR) so amplitudes.Mwpd.signalEnd controls the cap.
	setSignalStart(0.0);
	setNoiseStart(-(_cfg.analysisPreP + 30.0));
	setNoiseEnd(-_cfg.analysisPreP);

	setMinSNR(0);   // T0 has its own S/N termination; no scalar SNR gate
	_maxDur = static_cast<double>(config().signalEnd);   // integration cap [s]
	computeTimeWindow();
}


bool AmplitudeProcessor_Mwpd::setup(const Processing::Settings &settings) {
	if ( !Processing::AmplitudeProcessor::setup(settings) ) {
		return false;
	}

	_cfg = MwpdConfig();
	if ( !readMwpdConfig(settings, std::string("amplitudes.") + type(), _cfg) ) {
		return false;
	}

	applyConfig();

	// Travel-time table for the S-P window cap (graceful if unavailable). The
	// backend/model come from the standard amplitudes.ttt.interface/model
	// settings (AmplitudeProcessor::Config), defaulting to libtau/iasp91 as in
	// Early-est when unset.
	_ttt = nullptr;
	if ( _cfg.useSpCap ) {
		const std::string ttInterface =
			config().ttInterface.empty() ? "libtau" : config().ttInterface;
		const std::string ttModel =
			config().ttModel.empty() ? "iasp91" : config().ttModel;
		_ttt = Seiscomp::TravelTimeTableInterface::Create(ttInterface.c_str());
		if ( !_ttt || !_ttt->setModel(ttModel) ) {
			SEISCOMP_WARNING("%s: travel-time table '%s'/'%s' unavailable; "
			                 "S-P window cap disabled",
			                 type().c_str(), ttInterface.c_str(),
			                 ttModel.c_str());
			_ttt = nullptr;
		}
	}

	SEISCOMP_DEBUG("%s: HPcorner=%.3fHz HF=%.1f-%.1fHz preP=%.1fs maxDur=%.0fs spCap=%d",
	               type().c_str(), _cfg.highpassCorner, _cfg.hfFmin, _cfg.hfFmax,
	               _cfg.analysisPreP, _maxDur, _ttt != nullptr);
	return true;
}


double AmplitudeProcessor_Mwpd::computeSPSeconds() const {
	if ( !_ttt || !_environment.hypocenter || !_environment.receiver ) {
		return -1.0;
	}
	try {
		const double slat = _environment.hypocenter->latitude().value();
		const double slon = _environment.hypocenter->longitude().value();
		double sdep = 0.0;
		try { sdep = _environment.hypocenter->depth().value(); }
		catch ( ... ) {}
		const double rlat = _environment.receiver->latitude();
		const double rlon = _environment.receiver->longitude();
		double relev = 0.0;
		try { relev = _environment.receiver->elevation(); }
		catch ( ... ) {}

		const double tP = _ttt->computeTime("P", slat, slon, sdep, rlat, rlon, relev);
		const double tS = _ttt->computeTime("S", slat, slon, sdep, rlat, rlon, relev);
		if ( tP > 0.0 && tS > 0.0 && tS > tP ) {
			return tS - tP;
		}
	}
	catch ( ... ) {}
	return -1.0;
}


bool AmplitudeProcessor_Mwpd::fail(bool windowFull, FailureCode code,
                                   const char *reason) {
	if ( !windowFull ) {
		// More data may still resolve it: stay InProgress.
		return false;
	}

	// The whole window has been seen, so this is final. A terminal status set
	// here is kept by the base class, which otherwise reports a generic
	// "Error (3)" without telling why.
	SEISCOMP_DEBUG("%s.%s.%s: Mwpd failed (error %d): %s",
	               _environment.networkCode.c_str(),
	               _environment.stationCode.c_str(),
	               _environment.locationCode.c_str(),
	               static_cast<int>(code), reason);
	setStatus(Error, static_cast<double>(code));
	return false;
}


const DoubleArray *AmplitudeProcessor_Mwpd::processedData(Component comp) const {
	return comp == targetComponent() ? &_processedData : nullptr;
}


bool AmplitudeProcessor_Mwpd::computeAmplitude(
	const DoubleArray &data,
	size_t i1, size_t i2,
	size_t /*si1*/, size_t /*si2*/,
	double offset,
	AmplitudeIndex *dt,
	AmplitudeValue *amplitude,
	double *period, double *snr) {

	const double fsamp = _stream.fsamp;
	if ( fsamp <= 0.0 ) {
		setStatus(Error, 1);
		return false;
	}
	const double deltaTime = 1.0 / fsamp;

	// The T0 envelope band must lie below the Nyquist frequency, otherwise the
	// band-pass is meaningless (e.g. 1-5 Hz on a 1 or 10 sps channel).
	if ( _cfg.hfFmax >= 0.5 * fsamp ) {
		SEISCOMP_WARNING("%s.%s.%s: Mwpd needs a sampling rate above %.1f Hz "
		                 "for the %.1f-%.1f Hz T0 envelope band, got %.2f Hz",
		                 _environment.networkCode.c_str(),
		                 _environment.stationCode.c_str(),
		                 _environment.locationCode.c_str(),
		                 2.0 * _cfg.hfFmax, _cfg.hfFmin, _cfg.hfFmax, fsamp);
		setStatus(InvalidSamplingFreq, fsamp);
		return false;
	}

	const double gain = std::fabs(_streamConfig[targetComponent()].gain);
	if ( gain == 0.0 ) {
		setStatus(MissingGain, 1);
		return false;
	}

	const int n      = static_cast<int>(i2);          // end of usable window
	const int iPick  = static_cast<int>(i1);           // signalStart = pick
	const int preP   = static_cast<int>(_cfg.analysisPreP * fsamp + 0.5);
	const int iStart = iPick - preP;                   // integration start

	// Data available after the pick, and whether the whole window up to
	// signalEnd has arrived. Until it has, every failure below only means
	// "keep waiting"; once it has, a failure is final (see fail()).
	const double availDur = (n - iPick) * deltaTime;
	const bool windowFull = availDur >= _maxDur - 1.0;

	if ( iStart < 0 || n > static_cast<int>(data.size()) || n - iPick < 16 ) {
		// Not enough data past the pick yet. With incremental updates this is a
		// "keep waiting" state, NOT an error: leave the status InProgress so the
		// base keeps feeding. (A terminal status here would kill the processor.)
		return fail(windowFull, FailNoData, "not enough data around the pick");
	}

	const double *raw = static_cast<const double *>(data.data());

	// =====================================================================
	//  1) BRB-HP displacement and its positive/negative running integrals.
	// =====================================================================
	// Velocity (counts -> m/s), demeaned by the noise offset, high-passed at
	// the BRB-HP corner. We keep it as _processedData for inspection.
	_processedData.resize(n);
	double *vel = _processedData.typedData();
	for ( int i = 0; i < n; ++i ) {
		vel[i] = (raw[i] - offset) / gain;
	}

	ButterworthHighpass<double> hp(_cfg.hpOrder, _cfg.highpassCorner, fsamp);
	hp.apply(n, vel);

	// Running single integral (displacement) and double integral split into
	// positive- and negative-displacement lobes (Early-est mwpd loop).
	const int nAcc = (n - iStart) + 1;     // index 0 == analysis start
	std::vector<double> intPos(nAcc, 0.0);
	std::vector<double> intNeg(nAcc, 0.0);
	double intSum = 0.0, accPos = 0.0, accNeg = 0.0;
	int k = 0;
	for ( int i = iStart; i < n; ++i ) {
		++k;
		intSum += vel[i] * deltaTime;          // displacement [m]
		const double area = intSum * deltaTime; // [m*s]
		if ( intSum >= 0.0 ) {
			accPos += area;
		}
		else {
			accNeg += -area;
		}
		intPos[k] = accPos;
		intNeg[k] = accNeg;
	}

	// =====================================================================
	//  2) High-frequency envelope and the source duration T0 (durRaw).
	// =====================================================================
	double durRaw;          // source-duration estimate [s] (used for the ramp)
	bool   t0Terminated = false; // T0 search hit a termination criterion (final)
	double peakRelSec  = -1.0;   // time of the envelope peak after P (debug)
	double snStopSec   = -1.0;   // time after P the S/N/peak-ratio test stopped the search
	double peakToNoise = -1.0;   // envelope peak / noise reference (diagnostics)

	if ( _cfg.fixedDuration ) {
		durRaw = _cfg.fixedDurationVal;
		t0Terminated = true;
	}
	else {
		std::vector<double> env(n);
		for ( int i = 0; i < n; ++i ) {
			env[i] = raw[i];
		}
		ButterworthBandpass<double> bp(_cfg.hfOrder, _cfg.hfFmin, _cfg.hfFmax, fsamp);
		bp.apply(n, env.data());
		for ( int i = 0; i < n; ++i ) {
			env[i] *= env[i];                  // square
		}
		// Half-width in samples as Early-est: 1 + round(halfWidth / dt).
		const int smoothHW = 1 + static_cast<int>(_cfg.smoothHalfWidth * fsamp + 0.5);
		boxcarSmooth(env, smoothHW);
		// NOTE: env stays as the squared (power) envelope -- Early-est's
		// data_float_t50 is squared-then-smoothed and is NOT square-rooted; the
		// 90/80/50/20% level tracking below runs on power, so a "20% of peak"
		// crossing is at 0.2 in power (= ~0.45 in amplitude).

		// Level tracking from the pick onward (Early-est T0 loop).
		double ampNoise = env[iPick];
		if ( ampNoise <= 0.0 ) {
			ampNoise = DBL_MIN;
		}
		double ampPeak = -1.0;
		int    idxPeak = 0;
		double amp90 = -1.0, amp80 = -1.0, amp50 = -1.0, amp20 = -1.0;
		int idx90 = 0, idx80 = 0, idx50 = 0, idx20 = 0;
		const int minDurSamp = static_cast<int>(_cfg.minDuration * fsamp + 0.5);
		const int smooth2    = static_cast<int>(2.0 * _cfg.smoothHalfWidth * fsamp + 0.5);
		durRaw = -1.0;

		for ( int i = iPick; i < n; ++i ) {
			const double amp = env[i];
			const int rel = i - iPick;

			if ( amp > ampPeak ) {             // new peak: unset all levels
				ampPeak = amp;
				idxPeak = rel;
				amp90 = amp80 = amp50 = amp20 = -1.0;
			}
			else {
				if ( amp90 < 0.0 ) {
					if ( amp <= 0.9 * ampPeak ) {
						amp90 = amp;
						idx90 = rel;
					}
				}
				else if ( amp > 0.9 * ampPeak ) {
					amp90 = amp80 = amp50 = amp20 = -1.0;
				}
				if ( amp80 < 0.0 ) {
					if ( amp <= 0.8 * ampPeak ) {
						amp80 = amp;
						idx80 = rel;
					}
				}
				else if ( amp > 0.8 * ampPeak ) {
					amp80 = amp50 = amp20 = -1.0;
				}
				if ( amp50 < 0.0 ) {
					if ( amp <= 0.5 * ampPeak ) {
						amp50 = amp;
						idx50 = rel;
					}
				}
				else if ( amp > 0.5 * ampPeak ) {
					amp50 = amp20 = -1.0;
				}
				if ( amp20 < 0.0 ) {
					if ( amp <= 0.2 * ampPeak ) {
						amp20 = amp;
						idx20 = rel;
						durRaw = durationFromLevels(idx90, idx80, idx50, idx20,
						                            deltaTime, _cfg.durationFloor);
					}
				}
				else if ( amp > 0.2 * ampPeak ) {
					amp20 = -1.0;
				}

				// Terminate once below the S/N or peak ratio (after min dur).
				if ( rel > minDurSamp &&
				     ( amp / ampNoise < _cfg.snT0End ||
				       amp / ampPeak  < _cfg.peakRatioT0End ) ) {
					t0Terminated = true;
					snStopSec = rel * deltaTime;
					break;
				}
			}

			// Terminate if well past twice the established duration.
			if ( durRaw > 0.0 && amp20 > 0.0 &&
			     rel > static_cast<int>(2.0 * durRaw * fsamp + 0.5) &&
			     rel > smooth2 ) {
				t0Terminated = true;
				break;
			}
		}

		peakRelSec = idxPeak * deltaTime;
		peakToNoise = ampPeak / ampNoise;
	}

	// =====================================================================
	//  3) S-P-capped integration over the source duration T0.
	// =====================================================================
	// Early-est integrates the displacement over min(T0, S-P, MAX_MWPD_DUR)
	// (calculate_Raw_Mwpd_Mag / timedomain_processing.c ~1762). Under progressive
	// updates we only finalize once T0 is stable -- its search terminated
	// (t0Terminated) or the full window has streamed -- otherwise the value would
	// be locked on a transient early T0. Until then, keep waiting (InProgress);
	// if T0 never resolves by window end the station is dropped (MWPD_INVALID).
	if ( durRaw <= 0.0 ) {
		char reason[256];
		if ( snStopSec >= 0.0 ) {
			snprintf(reason, sizeof(reason),
			         "T0 not resolved: the T0 search stopped at %.1f s after P "
			         "on its S/N or peak-ratio test before the HF envelope fell "
			         "below 20 %% of its peak (peak at %.1f s, peak/noise %.2f)",
			         snStopSec, peakRelSec, peakToNoise);
		}
		else {
			snprintf(reason, sizeof(reason),
			         "T0 not resolved: the HF envelope never fell below 20 %% "
			         "of its peak (peak at %.1f s, peak/noise %.2f)",
			         peakRelSec, peakToNoise);
		}
		return fail(windowFull, FailT0Unresolved, reason);
	}
	if ( !t0Terminated && !windowFull ) {
		return false;                       // T0 still provisional -> wait
	}

	if ( durRaw > _maxDur ) {
		durRaw = _maxDur;
	}
	const double sp = computeSPSeconds();
	double integDur = durRaw;
	if ( sp > 0.0 && integDur > sp ) {
		integDur = sp;                      // S-P cap on the integration window
	}
	if ( availDur < integDur - 1.0 ) {
		return false;                       // data must cover the window -> wait
	}

	int idxDur = static_cast<int>((integDur + _cfg.analysisPreP) / deltaTime + 0.5);
	if ( idxDur >= nAcc ) {
		idxDur = nAcc - 1;
	}
	if ( idxDur < 1 ) {
		return fail(windowFull, FailNoWindow,
		            "integration window shorter than one sample");
	}

	double amplitudeIntegral = std::max(intPos[idxDur], intNeg[idxDur]);  // [m*s]
	if ( amplitudeIntegral <= 0.0 ) {
		return fail(windowFull, FailNoIntegral,
		            "displacement integral over T0 is not positive");
	}

	// Emit the integral in nm*s (as Mwp emits nm); carry the source-duration T0
	// as the period (the base divides period by fsamp, so multiply here).
	amplitude->value = amplitudeIntegral * 1.0e9;
	*period = durRaw * fsamp;
	*snr = 1000000.0;

	dt->index = iPick;
	dt->begin = iStart - iPick;
	dt->end   = idxDur + iStart - iPick;

	setStatus(Finished, 100.0);             // T0 stable -> finalize
	SEISCOMP_DEBUG("%s.%s.%s: Mwpd FINAL ampInt=%g nm*s T0raw=%.1fs peak@%.1fs "
	               "S-P=%.1fs integDur=%.1fs win=%.0fs (pos=%g neg=%g) gain=%g",
	               _environment.networkCode.c_str(),
	               _environment.stationCode.c_str(),
	               _environment.locationCode.c_str(),
	               amplitude->value, durRaw, peakRelSec, sp, integDur, availDur,
	               intPos[idxDur] * 1.0e9, intNeg[idxDur] * 1.0e9, gain);

	return true;
}


}  // anonymous namespace
}
}
}
