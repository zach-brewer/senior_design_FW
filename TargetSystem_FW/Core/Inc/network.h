/**
 * @file    network.h
 * @brief   W5500 TCP network interface for TDOA Nucleo firmware.
 *
 *  Nucleo acts as TCP CLIENT, connecting to the PC backend (server).
 *  All public functions declared here are implemented in network.c.
 */

#ifndef NETWORK_H
#define NETWORK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>

/**
 * @brief  Initialise the W5500 chip: GPIO reset, SPI callbacks,
 *         buffer sizes, and static IP/MAC configuration.
 *         Must be called once before Network_ConnectBlocking().
 * @return true  if the W5500 responds correctly over SPI (version = 0x04).
 *         false if the chip is absent or SPI is wired incorrectly.
 */
bool Network_Init(void);

/**
 * @brief  Open TCP socket 0 and connect to the PC backend.
 *         Retries indefinitely (2-second pause between attempts) so the
 *         Nucleo keeps trying even if the backend starts after the board.
 *         Blocks until a connection is established.
 */
void Network_ConnectBlocking(void);

/**
 * @brief  Receive pending bytes from the TCP socket, assemble
 *         newline-terminated lines, and dispatch each to
 *         Protocol_ProcessLine().  Call this every main-loop iteration.
 */
void Network_Poll(void);

/**
 * @brief  Send a NUL-terminated ASCII string followed by '\n' over TCP.
 * @param  line  String to send (must not contain '\n').
 * @return true if the send was accepted, false if disconnected.
 */
bool Protocol_SendLine(const char *line);

/**
 * @brief  Flush any pending output (no-op for the blocking ioLibrary,
 *         provided for API symmetry with Protocol_Flush in protocol.h).
 */
void Protocol_Flush(void);

#ifdef __cplusplus
}
#endif

#endif /* NETWORK_H */
