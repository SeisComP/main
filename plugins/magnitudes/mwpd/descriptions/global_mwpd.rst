:math:`M_{wpd}` is a per-station **duration--amplitude moment magnitude** for
large earthquakes, determined from teleseismic *P* waveforms. It integrates the
broad-band *P*-wave ground displacement over the apparent source duration
:math:`T_0`, after Lomax & Michelini (2009), and is a port of the Mwpd
implementation in Early-est (A. Lomax). Because it integrates over the whole
source duration rather than taking the peak (as :math:`M_{wp}` does), it does
**not saturate** for events with long rupture duration, such as tsunami
earthquakes and great earthquakes.

The plugin contributes both an amplitude processor and a magnitude processor of
type ``Mwpd``. Both use the vertical broad-band component only.

Method
======

Given the far-field *P* displacement :math:`u(t)` for a source of duration
:math:`T_0`, the scalar seismic moment is (Tsuboi et al. 1995; Lomax &
Michelini 2009)

.. math::

   M_0 = C_M \int_{t_P}^{t_P + T_0} u(t)\, \mathrm{d}t ,

where :math:`t_P` is the *P*-arrival time. The implementation accumulates the
running displacement integral separately over its **positive and negative
lobes** (to separate the direct *P* wave from later reflected/secondary phases
of opposite polarity, eq. 3 of Lomax & Michelini 2009) and uses the larger of the two at
:math:`T_0`. The moment magnitude follows the standard relation

.. math::

   M_{wpd}^{\mathrm{raw}} = \tfrac{2}{3}\left(\log_{10} M_0 - 9.1\right)
                            - C_\Delta(\Delta, h) ,

with a distance correction :math:`C_\Delta` (INGV/Early-est, subtracted; zero
for :math:`h>100` km), then a PREM step depth correction :math:`C_h(h)` and a
moment-scaling term for great/slow events:

.. math::

   M_{wpd} = M_{wpd}^{\mathrm{raw}} + C_h(h)
             + r\,(M_{wpd}^{\mathrm{raw}} - 7.2)\cdot 0.45 ,
   \qquad r = \mathrm{clip}\!\left(\tfrac{T_0-90}{110-90},\,0,\,1\right).

The last term is the moment scaling of Lomax & Michelini (2009, eq. 5a),
:math:`M_0 = \hat M_0 (\hat M_0 / M_0^{\mathrm{cut}})^{0.45}` with
:math:`M_0^{\mathrm{cut}}` equivalent to :math:`M_w\approx 7.2`, written in
magnitude units. The paper applies it to interplate-thrust and tsunami
earthquakes, which cannot be identified in real time; as in Early-est, the
plugin instead applies it through the duration ramp :math:`r`, i.e. only to
events with :math:`T_0 > 90` s (great and slow events), fully from 110 s.

Amplitude
=========

For each *P* pick on the vertical broad-band, the amplitude processor:

#. restitutes counts to ground velocity (sensitivity gain) and high-passes with
   a Butterworth filter at a **0.005 Hz** corner (the Early-est BRB-HP filter);
   a low corner is essential to retain the long-period displacement that
   carries the moment of great earthquakes;
#. single-integrates to displacement and accumulates the running double
   integral into positive/negative lobes;
#. estimates the **apparent source duration** :math:`T_0` from the
   high-frequency envelope: the raw trace is band-passed 1--5 Hz (Butterworth,
   order 4), squared and smoothed with a causal 10 s boxcar (the mean of the
   preceding 10 s), and :math:`T_0` is derived from the times at which this
   envelope last drops below 90/80/50/20 % of its peak (eq. B1 of Lomax &
   Michelini 2009). The search ends once the envelope falls below 3 times its
   value at the pick (which, the boxcar being causal, is the pre-*P* noise
   level) or below 2.5 % of its peak, but not before 20 s after *P*. Only
   ratios of the envelope are used, so it needs no gain correction. The filter
   and smoother follow Early-est; the 2009 paper used a Gaussian filter
   centred at 1 Hz and a 10 s triangle. The band requires a sampling rate
   above 10 Hz;
#. integrates over :math:`\min(T_0,\ t_S-t_P,\ \mathtt{signalEnd})` --- the
   :math:`S\!-\!P` cap (from a travel-time table) keeps the integral free of
   *S* and surface-wave energy.

The amplitude carries the displacement integral (unit ``nm*s``); :math:`T_0` is
carried as the amplitude period. In real-time application, the computation is
progressive: the processing is updated as new data arrives and finalised once
:math:`T_0` is resolved.

Magnitude
=========

The magnitude processor reads the displacement integral (``nm*s``) and
:math:`T_0` (period) and applies the relations above, with the moment constant

.. math::

   C_M = 4\pi\,\rho\,V_p^{3}\,F_p \cdot \tfrac{10000}{90}\cdot 1000
       \approx 4.68\times10^{21}

(Tsuboi constant; :math:`\rho=3400`, :math:`V_p=7900`, :math:`F_p=2`). The
network magnitude is the average of the station :math:`M_{wpd}` values
configured in :ref:`scmag` (``magnitudes.average``; by default the mean for
fewer than 4 stations, otherwise the 25 % trimmed mean).

:math:`M_{wpd}` is itself a moment magnitude, calibrated against reference
:math:`M_w` (see below), so the plugin defines no :math:`M_w` conversion and
:ref:`scmag` creates no :math:`M_w(M_{wpd})` magnitude by default. As for any
magnitude type, one can be added with the piecewise-linear table
``magnitudes.Mwpd.MwMapping`` in the module configuration; it maps the
network :math:`M_{wpd}`, not the station values.

Calibration
===========

The implementation was validated against GCMT moment magnitudes for 1175 events
(:math:`M_w` 6.0--8.8, 2015--2026), processed through this algorithm with
broad-band stations from global networks (median 30 stations per event).
:math:`M_{wpd}` shows **no saturation**: from :math:`M_w` 7.0 upwards it tracks
:math:`M_w^{\mathrm{CMT}}` along the 1:1 line (mean difference +0.01,
:math:`\sigma = 0.15`, 142 events), in line with Lomax & Michelini (2009),
which reports :math:`M_{wpd}` matching :math:`M_w^{\mathrm{CMT}}` within
:math:`\pm 0.2`.

.. figure:: media/mwpd_calibration.png
   :width: 16cm
   :align: center

   :math:`M_{wpd}` (this plugin) versus GCMT :math:`M_w` for 1175 events,
   coloured by source depth. Over all events: mean difference +0.15,
   :math:`\sigma = 0.16`, correlation r = 0.94.

Mean difference :math:`M_{wpd} - M_w^{\mathrm{CMT}}` by magnitude band, with
the median number of stations and the median :math:`T_0`:

=============  ======  =====  ====  ========  ===========
:math:`M_w`    mean    sigma  N     stations  :math:`T_0`
=============  ======  =====  ====  ========  ===========
6.0 -- 6.5     +0.20   0.13   781   27        21 s
6.5 -- 7.0     +0.07   0.15   252   33        26 s
7.0 -- 7.5     +0.01   0.13    95   37        30 s
7.5 -- 8.0      0.00   0.21    40   39        58 s
8.0 -- 9.5     -0.05   0.14     7   41        82 s
=============  ======  =====  ====  ========  ===========

and by source depth:

================  ======  =====  ====  ======================  ===========================
depth (km)        mean    sigma  N     mean, :math:`M_w` < 7   mean, :math:`M_w` :math:`\ge` 7
================  ======  =====  ====  ======================  ===========================
0 -- 70           +0.18   0.16   875   +0.20                   +0.01
70 -- 300         +0.08   0.13   198   +0.09                   -0.01
300 -- 800        +0.06   0.10   102   +0.08                   -0.03
================  ======  =====  ====  ======================  ===========================

Below :math:`M_w` 7.0, :math:`M_{wpd}` is biased high, most strongly for
shallow :math:`M_w` 6.0--6.5 events. This follows from the Early-est design
that the plugin reproduces: the displacement is integrated over the raw
:math:`T_0`, which includes the delay of the causal 10 s smoothing of the HF
envelope (Early-est removes this delay only from the :math:`T_0` it displays).
For short sources the smoothing therefore dominates the integration window,
and the median :math:`T_0` of :math:`M_w` 6.0--6.5 events is about 20 s. This
is consistent with Early-est not reporting :math:`M_{wpd}` below about 7.0
(see `Preferred magnitude`_).

Because :math:`M_{wpd}` is reported as a moment magnitude, no correction is
applied by default. If :math:`M_{wpd}` is used below :math:`M_w` 7.0, the bias
can be removed without code changes using the standard SeisComP mechanisms:
a linear station correction :math:`M_{wpd}' = a\,M_{wpd} + b` via
``magnitudes.Mwpd.multiplier`` / ``magnitudes.Mwpd.offset`` in the global
bindings (per station, optionally per region), or a separate
:math:`M_w(M_{wpd})` magnitude via ``magnitudes.Mwpd.MwMapping`` (see above).
Operators should derive these from a regression against their own reference
magnitudes.

Preferred magnitude
===================

Early-est is deliberately conservative with :math:`M_{wpd}` at smaller
magnitudes: it does not report or alert it below :math:`M_{wpd}\approx 7.0`
and only makes it the event's preferred magnitude from
:math:`M_{wpd}\gtrsim 8.0` (A. Lomax, pers. comm., 2026, suggests this could
be lowered to approximately 7.5). These are settings of Early-est
(``alert.mwpd_min``, ``preferred.min_value.mwpd``), not SeisComP parameters.

In SeisComP, :ref:`scevent` selects the preferred magnitude. It treats every
magnitude type whose name starts with "Mw" as a moment magnitude, so
:math:`M_{wpd}` itself is handled like :math:`M_{wp}` and :math:`M_w(m_B)`:

* it is a candidate only if ``Mwpd`` is listed in
  ``eventAssociation.magTypes`` (it is not by default), apart from the
  last-resort choice made when ``eventAssociation.enableFallbackMagnitude``
  is set and no listed magnitude qualifies;
* it needs at least ``eventAssociation.minMwCount`` station magnitudes
  (default 8);
* with fewer than ``eventAssociation.mbOverMwCount`` station magnitudes
  (default 30), the average of :math:`M_{wpd}` and :math:`m_b` must reach
  ``eventAssociation.mbOverMwValue`` (default 6.0), and :math:`M_{wpd}` needs
  at least half as many stations as :math:`m_b`;
* once eligible, a moment magnitude is preferred over all other types.

``mbOverMwValue`` is the closest equivalent to Early-est's
``preferred.min_value.mwpd``, but it applies to all moment-magnitude types.
Neither scamp nor scmag can make the computation of :math:`M_{wpd}` depend on
the value of another magnitude.

A threshold on :math:`M_{wpd}` itself can be set with ``MwMapping``, which is
interpolated but never extrapolated: with, for example,

.. code-block:: properties

   magnitudes.Mwpd.MwMapping = 7.0:7.0, 10:10

in :file:`global.cfg`, :ref:`scmag` creates :math:`M_w(M_{wpd})` only when the
network :math:`M_{wpd}` is 7.0 or larger; :math:`M_{wpd}` itself is computed as
usual. List ``Mw(Mwpd)`` instead of ``Mwpd`` in ``eventAssociation.magTypes``
to use it. If later station magnitudes of the same origin bring
:math:`M_{wpd}` back below the threshold, the :math:`M_w(M_{wpd})` already
created keeps its last value.

Configuration
=============

Add ``mwpd`` to the ``plugins`` parameter and add ``Mwpd`` to the
``amplitudes`` of :ref:`scamp` and the ``magnitudes`` of :ref:`scmag` (and of
:ref:`scolv` for interactive use).

All Mwpd parameters are **global binding** parameters: set them in an
amplitude or magnitude profile named ``Mwpd`` of the global bindings, not in
:file:`global.cfg`, where they are ignored. The defaults reproduce Early-est;
the most important amplitude parameter is ``amplitudes.Mwpd.highpassCorner``
(0.005 Hz --- keep low). The default distance range is 5--105° for both the
amplitude and the magnitude; ``amplitudes.Mwpd.minDist``/``maxDist`` and
``magnitudes.Mwpd.minDist``/``maxDist`` override it.

To measure :math:`M_{wpd}` only on selected broad-band stations, set
``amplitudes.Mwpd.enable = false`` in the default global binding profile and
``true`` in a profile assigned to those stations. :ref:`scamp` measures on the
channel of the pick unless ``amptool.streamFromBindings`` is set, in which case
it uses the location and channel configured in the global bindings
(``detecLocid``, ``detecStream``). The channel needs a sampling
rate above 10 Hz (for the 1--5 Hz envelope band); otherwise the amplitude fails
with status *invalid sampling frequency*.

The plugin sets its own time windows and quality gate, which take precedence
over the generic amplitude binding parameters ``noiseBegin``, ``noiseEnd``,
``signalBegin`` and ``minSNR``: the noise window is
:math:`[-(\mathtt{analysisPreP}+30), -\mathtt{analysisPreP}]` s and the signal
window starts at the pick, without an SNR threshold (the :math:`T_0` search has
its own signal-to-noise termination). ``signalEnd`` (default 1200 s) caps the
integration and the :math:`T_0` search.

Because :math:`M_{wpd}` integrates over the source duration, it requires a
long post-*P* window (up to ``signalEnd``), so the final value has higher
latency than :math:`M_{wp}`. The amplitude is emitted as soon as :math:`T_0`
is resolved; a station is only given up once the whole window up to
``signalEnd`` has been processed. The status then tells why (shown, e.g., in
:ref:`scolv` as *error (N)*):

=====  =================================================================
Error  Meaning
=====  =================================================================
10     not enough data around the pick
11     :math:`T_0` not resolved: the envelope did not fall below 20 % of
       its peak before the :math:`T_0` search ended
12     the displacement integral over :math:`T_0` is not positive
13     the integration window is shorter than one sample
=====  =================================================================

For faster tsunami early warning, Lomax & Michelini (2013) describe
:math:`M_{wpd}\mathrm{(RT)}`, a real-time variant that uses a smaller minimum
station distance and avoids some of the duration estimation and re-scaling;
it is not implemented in this plugin.

References
==========

* Lomax, A. & Michelini, A. (2009). :math:`M_{wpd}`: a duration--amplitude
  procedure for rapid determination of earthquake magnitude and tsunamigenic
  potential from *P* waveforms. *Geophys. J. Int.* **176**, 200--214,
  doi:10.1111/j.1365-246X.2008.03974.x
* Lomax, A. & Michelini, A. (2013). Tsunami early warning within five minutes.
  *Pure Appl. Geophys.* **170**, 1385--1395, doi:10.1007/s00024-012-0512-6
* Tsuboi, S. et al. (1995). Rapid determination of :math:`M_w` from broadband
  *P* waveforms. *Bull. Seismol. Soc. Am.* **85**, 606--613.
