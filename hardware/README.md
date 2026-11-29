# Hardware / 硬件

The current build uses one ESP-Mosaico S31 controller, its rigidly attached H2 camera, three propeller motors, DRV8833 drivers, a BMP581 barometer and an SG90 servo driven by PCA9685. The onboard BMI270 is the current flight attitude source.

当前整机由 Mosaico 统一控制。屏幕和相机刚性连接、朝向艇头；自动动作以已保存的配平姿态为基准。外置艇身 IMU 的身份与轴向验证列入后续路线。

| Part / 部件 | Connection / 连接 | Role / 用途 |
| --- | --- | --- |
| M1 | GPIO46 / GPIO47 → DRV8833 | Yaw; positive turns the bow left / 左右转向，正转向左 |
| M2 | GPIO11 / GPIO10 → DRV8833 | Lift; positive moves up / 升降，正转向上 |
| M3 | GPIO38 / GPIO5 → DRV8833 | Forward/reverse; positive moves forward / 前后，正转向前 |
| H2 camera | Directly attached to Mosaico / 保持直插 | Preview, visual questions, photography and person detection |
| BMP581 | 3V3, GND, SDA GPIO0, SCL GPIO1 | Pressure, temperature, relative height / 气压、温度、相对高度 |
| PCA9685 | VCC 3V3, GND, SDA GPIO0, SCL GPIO1 | Servo PWM on channel 0 / 通道 0 控制舵机 |
| SG90 | Channel 0 PWM, V+, GND | −15° raises the head, +15° lowers it / −15°抬头，+15°低头 |

## Power / 供电

Mosaico uses USB or its own battery. Motor power goes to DRV8833 VM/GND. PCA9685 VCC is the logic supply; V+ is the separate servo supply. All signal grounds share a reference.

现场 SG90 已用独立 1S 电池完成点动；正式带载电源按实际舵机额定与压降测试确定。5V 方案可使用独立稳压支路接 PCA V+/GND。修改接线和更新固件时，断开推进和舵机两路动力，保留 USB 及逻辑线。

## Shared bus / 共享总线

BMP581 is observed at `0x47`, PCA9685 at `0x40`. H2 camera control shares the external I²C bus. An external BMI270 would need `0x69`; the camera uses `0x68`. The onboard BMI270 uses a separate bus.

BMP581 has bounded retry and local recovery. If timeouts recur, record the original fault before restarting detection, then isolate wiring, supply and bus loading. Acceptance separates board detection, stable samples, servo movement and powered airship behavior.
