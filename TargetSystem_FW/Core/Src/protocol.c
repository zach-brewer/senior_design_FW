/**
 * @file    protocol.c
 * @brief   ASCII line protocol handler — PC ↔ Nucleo command set.
 *
 * Changes vs. original submitted file
 * ------------------------------------
 * 1. Command "timestamps" renamed to "times" to match what the PC backend
 *    actually sends (tcp_listener.py: send_times_request() sends "times").
 * 2. Reply format for "times" changed from "TIMES %x %x %x %x" to plain
 *    "%lu %lu %lu %lu" (bare decimal integers, no prefix).  The backend's
 *    _handle_shot() and send_times_request() both expect bare decimal
 *    integers; hex would cause int() to raise ValueError.
 *
 * Protocol summary (PC → Nucleo → PC)
 * ------------------------------------
 *  arm              no reply        arm all 4 channels
 *  reset            no reply        disarm / return to idle
 *  reboot           no reply        hardware system reset
 *  dac set <mv>     no reply        set trigger threshold (integer mV)
 *  dac?             <mv>            query threshold
 *  times            <m1> <m2> <m3> <m4>   latest timestamps (decimal µs)
 *  status           <hex fields>    full status dump
 *
 * Unsolicited (Nucleo → PC, sent automatically on STATE_TRIGGERED):
 *  <m1> <m2> <m3> <m4>             same bare-decimal format as "times" reply
 */

#include "protocol.h"
#include "network.h"

#include "app_fsm.h"
#include "capture.h"
#include "dac.h"
#include "main.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>

/* Pull in NVIC_SystemReset() */
#include "stm32g4xx_hal_cortex.h"

/* -------------------------------------------------------------------------
 * Internal helpers
 * ---------------------------------------------------------------------- */

/** Tokenise in-place; returns next whitespace-delimited token or NULL. */
static char *next_token(char **cursor)
{
    char *p = *cursor;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p == '\0') { *cursor = p; return NULL; }
    char *tok = p;
    while (*p && *p != ' ' && *p != '\t') ++p;
    if (*p) { *p = '\0'; ++p; }
    *cursor = p;
    return tok;
}

/** Convert ASCII char to lowercase. */
static char to_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

/** Case-insensitive string compare. */
static int cmd_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (to_lower(*a) != to_lower(*b)) return 0;
        a++; b++;
    }
    return (*a == '\0' && *b == '\0');
}

/* -------------------------------------------------------------------------
 * Reply helpers
 * ---------------------------------------------------------------------- */

void ReplyOK(const char *command)
{
    (void)command;
    Protocol_SendLine("OK");
}

void ReplyError(const char *code)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "error %s", code ? code : "ff");
    Protocol_SendLine(buf);
}

void ReplyFSMError(Result_t result)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "error %02x", (unsigned)(uint8_t)result);
    Protocol_SendLine(buf);
}

// void Protocol_Flush(void)
// {
//     /* ioLibrary sends are synchronous — nothing to flush */
// }

/* -------------------------------------------------------------------------
 * Protocol_ProcessLine
 * ---------------------------------------------------------------------- */

void Protocol_ProcessLine(char *line)
{
    if (line == NULL || line[0] == '\0') return;

    char *cursor = line;
    char *cmd    = next_token(&cursor);
    if (cmd == NULL) return;

    /* ------------------------------------------------------------------ */
    /* arm  — arm all 4 channels, no reply expected by backend             */
    /* ------------------------------------------------------------------ */
    if (cmd_eq(cmd, "arm")) {
        Result_t res = AppFSM_ProcessCommand(CMD_ARM_SYSTEM, CAPTURE_MASK);
        if (res != R_Ok) {
            ReplyFSMError(res);
        }
        /* Backend sends "arm" as fire-and-forget — no reply sent on success */
        return;
    }

    /* ------------------------------------------------------------------ */
    /* reset  — stop capture, return FSM to idle, no reply                 */
    /* ------------------------------------------------------------------ */
    if (cmd_eq(cmd, "reset")) {
        AppFSM_ProcessCommand(CMD_RECOVER, 0);
        return;
    }

    /* ------------------------------------------------------------------ */
    /* reboot  — hardware system reset, no reply                           */
    /* ------------------------------------------------------------------ */
    if (cmd_eq(cmd, "reboot")) {
        AppFSM_ProcessCommand(CMD_RESET, 0);
        NVIC_SystemReset();
        /* Does not return */
        return;
    }

    /* ------------------------------------------------------------------ */
    /* dac set <mv>  — set trigger threshold, no reply                     */
    /* ------------------------------------------------------------------ */
    if (cmd_eq(cmd, "dac")) {
        char *sub = next_token(&cursor);
        if (sub && cmd_eq(sub, "set")) {
            char *val_str = next_token(&cursor);
            if (val_str == NULL) { ReplyError("0a"); return; }

            uint32_t mv = 0;
            for (const char *p = val_str; *p; p++) {
                if (*p < '0' || *p > '9') { ReplyError("0a"); return; }
                mv = mv * 10u + (uint32_t)(*p - '0');
            }
            Result_t res = DAC_SetThreshold_mV((uint16_t)mv);
            if (res != R_Ok) { ReplyFSMError(res); }
            return; /* fire-and-forget: no reply on success */
        }
        ReplyError("0a");
        return;
    }

    /* ------------------------------------------------------------------ */
    /* dac?  — query DAC threshold; reply: "<mv>"                          */
    /* ------------------------------------------------------------------ */
    if (cmd_eq(cmd, "dac?")) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%lu", (unsigned long)DAC_GetThreshold_mV());
        Protocol_SendLine(buf);
        return;
    }

    /* ------------------------------------------------------------------ */
    /* times  — reply with latest 4 mic timestamps (bare decimal µs)       */
    /*                                                                      */
    /* FIX 1: command was "timestamps" — backend sends "times"             */
    /* FIX 2: format was "TIMES %x %x %x %x" — backend parses with int()  */
    /*         which rejects hex; must be bare decimal unsigned integers.  */
    /* ------------------------------------------------------------------ */
    if (cmd_eq(cmd, "times")) {
        /*
         * Read timestamps from the event buffer, NOT from Capture_GetStatus().
         *
         * Capture_Start() zeros status_t.timestamps[] at the top of every
         * acquisition cycle (including the re-arm after each REFRACTORY
         * period).  By the time the host sends "times", the FSM has already
         * re-armed at least once, so the live status always reads 0 0 0 0.
         *
         * The event buffer (AppFSM_GetEvent) holds the actual CCR values
         * latched by the hardware at the moment each comparator edge arrived.
         * Return the most-recent completed event.
         */
        uint8_t count = AppFSM_GetEventCount();
        if (count == 0U) {
            ReplyError("0c");
            return;
        }
        CaptureEvent_t event = {0};
        Result_t res = AppFSM_GetEvent((uint8_t)(count - 1U), &event);
        if (res != R_Ok) {
            ReplyFSMError(res);
            return;
        }
        char buf[64];
        snprintf(buf, sizeof(buf), "%lu %lu %lu %lu",
                 (unsigned long)event.timestamps[0],
                 (unsigned long)event.timestamps[1],
                 (unsigned long)event.timestamps[2],
                 (unsigned long)event.timestamps[3]);
        Protocol_SendLine(buf);
        return;
    }

    /* ------------------------------------------------------------------ */
    /* status  — reply with space-separated hex status fields              */
    /*  format: <sys_err> <fsm_err> <fsm_state> <flags> <active_mask>     */
    /*          <ts1> <ts2> <ts3> <ts4>                                    */
    /* ------------------------------------------------------------------ */
    if (cmd_eq(cmd, "status")) {
        CaptureStatus_t cap = {0};
        Capture_GetStatus(&cap);

        FSMState_t state  = AppFSM_GetState();
        uint8_t    flags  = (uint8_t)((cap.captured       & 0x0Fu)
                                    | (cap.capture_armed   << 4)
                                    | (cap.capture_complete << 5));

        char buf[128];
        snprintf(buf, sizeof(buf),
                 "%02x %02x %02x %02x %02x"
                 " %08lx %08lx %08lx %08lx",
                 (uint8_t)cap.error,
                 (uint8_t)AppFSM_GetLastError(),
                 (uint8_t)state,
                 flags,
                 (uint8_t)cap.active_mask,
                 (unsigned long)cap.timestamps[0],
                 (unsigned long)cap.timestamps[1],
                 (unsigned long)cap.timestamps[2],
                 (unsigned long)cap.timestamps[3]);
        Protocol_SendLine(buf);
        return;
    }

    /* Unknown command */
    ReplyError("0b");
}
