# POCO Pad X1 CPU tracing

The inherited Cliffs firmware DT describes eight CPU ETE sources that
reach a TMC ETF through the APSS, QDSS and AOSS funnels. The existing AOSS
QDSS clock provider owns the firmware clock vote. This layer retains the
OEM route, existing CoreSight autoload containment and the hardware trace
permission checks. The additional driver is a signed optional module.

On POCO Pad X1 the ETE, funnel and TMC modules register drivers only after
an explicit `uke_cpu_trace=1` load of the CoreSight framework. The kernel
RPM blocks ETM4x alias autoload in the system root. An explicit module load
remains available for CPU tracing. The AMBA
filter runs before device discovery for these drivers and admits only the
four fitted dynamic funnels and the on-chip ETF. The firmware-restricted
ETR branches remain outside this route. A TMC with the wrong implementation
or unavailable non-secure permission refuses probe. Other SoCs retain
normal upstream module behavior.

The cumulative Linux 7.3.7 build already incorporates the upstream
CoreSight changes from its Linux 7.3.6 runtime layer. This layer checks
those active source files before adding Uke admission and restores them
before the historical linked checks. The storage seed keeps the historical
manager configurations. The linked storage comparison uses the legacy
configuration after the CoreSight projection. The effective Image enables
the modular ETM4x/ETE source and its upstream context-ID dependency. The
projection verifies every other setting.

Fitted release acceptance requires an unchanged default boot, signed module
identities, the intended ETF and a bounded `cs_etm` recording and decode, then
module and clock release. Physical acceptance remains separate from compilation.
