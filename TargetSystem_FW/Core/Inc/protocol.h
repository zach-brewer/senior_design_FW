/**
 * @file    protocol.h
 * @brief   ASCII line protocol handler for the TDOA Nucleo firmware.
 *
 *  All commands arrive as NUL-terminated strings via Protocol_ProcessLine().
 *  Replies are sent back over TCP with Protocol_SendLine() (defined in
 *  network.c but also declared here so protocol.c can call it without
 *  creating a circular include).
 */

#ifndef PROTOCOL_H
#define PROTOCOL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include "result.h"

/**
 * @brief  Parse and execute one complete ASCII command line received from
 *         the PC backend.  Called by Network_Poll() for each '\n'-terminated
 *         line received over TCP.
 * @param  line  NUL-terminated, mutable ASCII string (may be modified).
 */
void Protocol_ProcessLine(char *line);

/**
 * @brief  Send a reply line over TCP (implemented in network.c).
 */
bool Protocol_SendLine(const char *line);

/**
 * @brief  Send "OK\n" reply.
 */
void ReplyOK(const char *command);

/**
 * @brief  Send "error <hex_code>\n" reply.
 * @param  code  Two-character hex string, e.g. "0a".
 */
void ReplyError(const char *code);

/**
 * @brief  Send "error <hex_code>\n" derived from a Result_t value.
 */
void ReplyFSMError(Result_t result);

/**
 * @brief  Flush pending output (no-op; provided for API symmetry).
 */
void Protocol_Flush(void);

#ifdef __cplusplus
}
#endif

#endif /* PROTOCOL_H */
