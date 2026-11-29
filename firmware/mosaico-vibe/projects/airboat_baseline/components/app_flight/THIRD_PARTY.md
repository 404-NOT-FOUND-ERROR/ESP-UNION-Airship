# Source attribution

`flight_math.c` adapts the six-axis Madgwick gradient and quaternion derivative
from the original AirPuff snapshot:

- Repository: https://gitee.com/esp-friends/esp-airpuff
- Fixed commit: `de62d9b7e8b687fb3cea962c62f4e550cc8d7288`
- File: `software/example/factory_demo/components/espp__filters/include/madgwick_filter.hpp`
- Source notice: Copyright 2026 Espressif Systems (Shanghai) CO LTD,
  SPDX-License-Identifier Apache-2.0.
- Local checked reference: `references/esp-airpuff/` at the workspace root;
  upstream license is retained there. Apache 2.0 text is also supplied in LICENSE.

The packaged component metadata identifies espp/filters 1.0.34 and the espp
repository; the adapted file's own Apache notice is preserved verbatim. The
Madgwick method is credited by that header to x-io's open IMU/AHRS algorithms.

AirBoat changes: pure C, standard `sqrt/hypot` math, FRD specific-force sign,
trusted-gravity initialization/correction, zero-gradient and finite guards,
explicit Euler convention, real timestamps, continuous epochs and leased
preview targets. No dependency on the whole espp filter library is introduced.
