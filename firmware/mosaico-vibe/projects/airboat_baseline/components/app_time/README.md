# Time jobs

Small, platform independent state machine for a walk reminder, a countdown and a
one-shot alarm. Each kind holds at most one job. A new confirmed setting replaces
only its own kind. Cancellation and dispatch remove the job; a fired job cannot
fire twice. No hardware, allocation, persistence, audio or network dependencies.

Zero-initialize `app_time_t`. Use `app_time_set_after` with monotonic milliseconds
for relative jobs (1 ms to 24 h). Read them often enough to keep the 32-bit elapsed
time unambiguous (within half the counter range). Time zone changes and clock
corrections do not affect elapsed time jobs. Use `app_time_set_alarm` with a
synchronized Unix clock and explicit UTC offset for the next local hour/minute.
It stores a Unix deadline and does not presume a system or phone time zone.

The caller owns task synchronization and decides whether to play, defer or drop a
due event. Use `app_time_read` to inspect a deadline without changing it and
`app_time_take` once a consumer accepts delivery.
