/**
 * Amiga timer adapter (WP1.2): timer.device EClock -> microseconds/milliseconds.
 *
 * ReadEClock is a timer.device vector (TimerBase), so the device is opened
 * lazily on the first query and closed from MK4_PalShutdown. Sleep() uses
 * DOS Delay(), which is itself timer.device based; it is not the WaitTOF
 * video beam.
 */
#include <exec/exec.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <exec/ports.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>

#include "types.h"
#include "portable/log.h"
#include "timer_math.h"

struct Device *TimerBase;

static struct MsgPort *s_port;
static struct timerequest *s_req;
static struct timerequest *s_sleep_req;
static int s_state = -1;        /* -1 = not tried, 0 = failed, 1 = open */
static int s_fail_count;

static int timer_open(void)
{
    if (s_state == 1)
        return 1;
    if (s_state == 0 && s_fail_count >= 4)
        return 0;

    s_state = 0;
    s_port = CreateMsgPort();
    if (s_port == 0) {
        if (s_fail_count++ == 0)
            MK4_LOG("timer.device: CreateMsgPort failed");
        return 0;
    }

    s_req = (struct timerequest *)CreateIORequest(s_port, sizeof *s_req);
    if (s_req == 0) {
        DeleteMsgPort(s_port);
        s_port = 0;
        if (s_fail_count++ == 0)
            MK4_LOG("timer.device: CreateIORequest failed");
        return 0;
    }

    if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK,
                   (struct IORequest *)s_req, 0) != 0) {
        DeleteIORequest((struct IORequest *)s_req);
        DeleteMsgPort(s_port);
        s_req = 0;
        s_port = 0;
        if (s_fail_count++ == 0)
            MK4_LOG("timer.device: OpenDevice(UNIT_ECLOCK) failed");
        return 0;
    }

    TimerBase = (struct Device *)s_req->tr_node.io_Device;

    /* A separate UNIT_MICROHZ request gives Sleep() millisecond precision;
     * Delay() only has the 20 ms DOS tick. */
    s_sleep_req = (struct timerequest *)CreateIORequest(s_port,
                                                        sizeof *s_sleep_req);
    if (s_sleep_req != 0 &&
        OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ,
                   (struct IORequest *)s_sleep_req, 0) != 0) {
        DeleteIORequest((struct IORequest *)s_sleep_req);
        s_sleep_req = 0;
    }

    s_state = 1;
    s_fail_count = 0;
    return 1;
}

void MK4_TimerShutdown(void)
{
    if (s_state == 1) {
        if (s_sleep_req != 0) {
            CloseDevice((struct IORequest *)s_sleep_req);
            DeleteIORequest((struct IORequest *)s_sleep_req);
        }
        CloseDevice((struct IORequest *)s_req);
        DeleteIORequest((struct IORequest *)s_req);
        DeleteMsgPort(s_port);
        TimerBase = 0;
    }
    s_req = 0;
    s_sleep_req = 0;
    s_port = 0;
    s_state = -1;
    s_fail_count = 0;
}

u32 QueryMicroTimer(void)
{
    struct EClockVal ev;
    u32 freq;

    if (!timer_open())
        return 0;

    freq = ReadEClock(&ev);
    return MK4_EclockToMicros(ev.ev_hi, ev.ev_lo, freq);
}

unsigned timeGetTime(void)
{
    struct EClockVal ev;
    u32 freq;

    if (!timer_open())
        return 0;

    freq = ReadEClock(&ev);
    return (unsigned)MK4_EclockToMillis(ev.ev_hi, ev.ev_lo, freq);
}

void Sleep(unsigned long ms)
{
    u32 secs;
    u32 micro;

    if (ms == 0)
        return;
    if (!timer_open() || s_sleep_req == 0) {
        Delay((ms + 19ul) / 20ul);
        return;
    }

    MK4_MsToTimer(ms, &secs, &micro);
    s_sleep_req->tr_node.io_Command = TR_ADDREQUEST;
    s_sleep_req->tr_time.tv_secs = secs;
    s_sleep_req->tr_time.tv_micro = micro;
    DoIO((struct IORequest *)s_sleep_req);
}
