param([Parameter(Mandatory=$true)][string]$ProjectRoot)
$parts=Join-Path $ProjectRoot 'components'
foreach ($name in @('app_flight','app_imu','app_motion_arbiter','app_motion_profile')) {
    "-I$parts\$name\include"
    if (Test-Path "$parts\$name\private") { "-I$parts\$name\private" }
}
foreach ($file in @('app_motor_control/app_motor_control_motion.c',
    'app_flight/app_flight.c','app_flight/flight_math.c','app_flight/flight_preview.c',
    'app_motion_arbiter/app_motion_arbiter.c','app_motion_profile/app_motion_profile.c')) {
    Join-Path $parts $file
}
