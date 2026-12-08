/***************************************************************************
 * SeisComP duration-amplitude moment-magnitude plugin (mwpd)              *
 *                                                                         *
 * Magnitude processor: displacement integral over T0 -> M0 -> Mwpd, with  *
 * the INGV_EE distance correction, the PREM step depth correction and the *
 * >90 s duration ramp. Faithful to Early-est calculate_Raw_Mwpd_Mag +     *
 * calculate_corrected_Mwpd_Mag.                                           *
 *                                                                         *
 * GNU Affero General Public License Usage - see LICENSE.                  *
 ***************************************************************************/


#define SEISCOMP_COMPONENT Mwpd

#include <seiscomp/logging/log.h>

#include <cfloat>
#include <cmath>

#include "mwpd.h"


namespace Seiscomp {
namespace Magnitudes {
namespace Mwpd {


namespace {

// Magnitude processor (registered as "Mwpd"). Turns the displacement integral
// into M0 and Mwpd, applying the distance, PREM depth and duration corrections.
// The source duration T0 arrives in the amplitude "period". Kept in this
// anonymous namespace: it self-registers below and is not used anywhere else.
class MagnitudeProcessor_Mwpd : public Processing::MagnitudeProcessor {
	public:
		MagnitudeProcessor_Mwpd();

	public:
		// Called by MagnitudeProcessor::setup() after it has reset all limits to
		// unset and before it reads the bindings, so the teleseismic range is the
		// default and magnitudes.Mwpd.minDist/maxDist still override it.
		void setDefaults() override {
			_minimumDistanceDeg = MWPD_DEFAULT_MIN_DIST;
			_maximumDistanceDeg = MWPD_DEFAULT_MAX_DIST;
		}

		bool setup(const Processing::Settings &settings) override;

		Status computeMagnitude(double amplitude, const std::string &unit,
		                        double period, double snr,
		                        double delta, double depth,
		                        const DataModel::Origin *hypocenter,
		                        const DataModel::SensorLocation *receiver,
		                        const DataModel::Amplitude *,
		                        const Locale *,
		                        double &value) override;

	private:
		MwpdConfig _cfg;
};


REGISTER_MAGNITUDEPROCESSOR(MagnitudeProcessor_Mwpd, MWPD_TYPE);


MagnitudeProcessor_Mwpd::MagnitudeProcessor_Mwpd()
: Processing::MagnitudeProcessor(MWPD_TYPE) {
	setDefaults();
}


bool MagnitudeProcessor_Mwpd::setup(const Processing::Settings &settings) {
	if ( !Processing::MagnitudeProcessor::setup(settings) ) {
		return false;
	}

	_cfg = MwpdConfig();
	if ( !readMwpdConfig(settings, std::string("magnitudes.") + type(), _cfg) ) {
		return false;
	}

	SEISCOMP_DEBUG("%s: dist=%.1f-%.1f deg distCorr=%d depthCorr=%d durRamp=%d",
	               type().c_str(), _minimumDistanceDeg.value_or(-1.0),
	               _maximumDistanceDeg.value_or(-1.0),
	               _cfg.useDistanceCorr, _cfg.useDepthCorr, _cfg.useDurationRamp);
	return true;
}


MagnitudeProcessor_Mwpd::Status
MagnitudeProcessor_Mwpd::computeMagnitude(
	double amplitude, const std::string &unit,
	double period, double /*snr*/,
	double delta, double depth,
	const DataModel::Origin *,
	const DataModel::SensorLocation *,
	const DataModel::Amplitude *,
	const Locale *,
	double &value) {

	if ( amplitude <= 0.0 ) {
		return AmplitudeOutOfRange;
	}

	// The displacement integral is carried in nm*s (as Mwp carries nm).
	double ampNmS = amplitude;
	if ( !convertAmplitude(ampNmS, unit, MWPD_AMP_UNIT) ) {
		return InvalidAmplitudeUnit;
	}

	// T0 (source duration) arrives in the amplitude period (seconds).
	const double duration = period;

	if ( depth < 0.0 ) {
		depth = 0.0;
	}

	// --- raw Mwpd (calculate_Raw_Mwpd_Mag) --------------------------------
	const double amplitudeIntegral = ampNmS * 1.0e-9;   // nm*s -> m*s
	double moment = mwpdMomentConstant(_cfg) * amplitudeIntegral * delta;
	if ( moment <= FLT_MIN ) {
		return Error;
	}

	double raw = (2.0 / 3.0) * (std::log10(moment) - 9.1);
	if ( _cfg.useDistanceCorr ) {
		raw -= mwpdDistanceCorrection(delta, depth);
	}

	// --- corrected Mwpd (calculate_corrected_Mwpd_Mag) --------------------
	double corr = raw;

	if ( _cfg.useDepthCorr ) {
		const double dc = mwpdDepthCorrection(depth);
		if ( dc > -998.0 ) {   // -999 marks an invalid (too-shallow) lookup
			corr += dc;
		}
	}

	// Moment scaling of Lomax & Michelini (2009) eq. 5a in magnitude form,
	// (raw - 7.2) * 0.45 (exponent 0.45, cut-off Mw 7.2). The paper applies it
	// to interplate-thrust/tsunami events; Early-est's
	// calculate_corrected_Mwpd_Mag (USE_MPWD_CORR) gates it by DURATION
	// instead -- only for T0 > 90 s (great/slow events), ramped linearly
	// 90->110 s. (Early-est's moment-gated variant, USE_MOMENT_CORR, is
	// disabled there.)
	if ( _cfg.useDurationRamp && duration > _cfg.durRampLow ) {
		double ramp = (duration - _cfg.durRampLow)
		              / (_cfg.durRampHigh - _cfg.durRampLow);
		if ( ramp > 1.0 ) {
			ramp = 1.0;
		}
		corr += ramp * (raw - _cfg.magCutoff) * _cfg.rampPow;
	}

	value = corr;

	SEISCOMP_DEBUG("%s: ampInt=%g nm*s T0=%.1fs delta=%.2f depth=%.1f "
	               "-> logM0=%.2f raw=%.2f Mwpd=%.2f",
	               type().c_str(), ampNmS, duration, delta, depth,
	               std::log10(moment), raw, value);

	return OK;
}


}  // anonymous namespace
}
}
}
