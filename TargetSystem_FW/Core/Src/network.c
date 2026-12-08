/**
 * @file    network.c
 * @brief   W5500 TCP network layer for TDOA Nucleo firmware.
 *
 * Changes vs. original submitted file
 * ------------------------------------
 * 1. Network_Init() was declared `static` — removed so main.c can call it.
 * 2. Network_Init() built a wiz_NetInfo struct but never applied it.
 *    Fixed: added GPIO reset, SPI callback registration, ctlwizchip() and
 *    ctlnetwork() calls so the chip is actually configured before connect.
 * 3. SERVER_IP was 192.168.1.1 (router) — corrected to 192.168.1.60 (PC).
 * 4. Network_Connect() no longer returns false on timeout; it retries until
 *    the connection succeeds. This prevents Error_Handler() killing the
 *    firmware when the backend isn't started before the Nucleo boots.
 * 5. Network_Init() now reads VERSIONR to verify W5500 SPI is working.
 * 6. All printf() removed — no UART output.
 */

#include "network.h"
#include "protocol.h"

/* STM32 HAL */
#include "main.h"   /* ETH_RST_*, ETH_CS_* GPIO defines */
#include "spi.h"    /* hspi3 handle */
#include <string.h>

/* WIZnet ioLibrary */
#include "wizchip_conf.h"
#include "w5500.h"
#include "socket.h"

/* -------------------------------------------------------------------------
 * Configuration
 * ---------------------------------------------------------------------- */
#define TCP_SOCKET      0           /* W5500 socket number to use     */
#define LOCAL_PORT      5006        /* Nucleo's local TCP port         */
#define SERVER_PORT     5005        /* PC backend listening port       */

static const uint8_t SERVER_IP[4] = {192, 168, 1, 60};  /* PC backend IP */

/* Expected W5500 chip version — always 0x04 */
#define W5500_VERSION   0x04U

/* -------------------------------------------------------------------------
 * Line-receive buffer
 * ---------------------------------------------------------------------- */
#define LINE_BUF_SIZE   256

static char     s_line_buf[LINE_BUF_SIZE];
static uint16_t s_line_len = 0;

/* -------------------------------------------------------------------------
 * SPI / CS callbacks registered with the ioLibrary
 * ---------------------------------------------------------------------- */

static void cs_select(void)
{
    HAL_GPIO_WritePin(ETH_CS_GPIO_Port, ETH_CS_Pin, GPIO_PIN_RESET);
}

static void cs_deselect(void)
{
    HAL_GPIO_WritePin(ETH_CS_GPIO_Port, ETH_CS_Pin, GPIO_PIN_SET);
}

static uint8_t spi_read_byte(void)
{
    uint8_t tx = 0xFFU, rx = 0x00U;
    HAL_SPI_TransmitReceive(&hspi3, &tx, &rx, 1, HAL_MAX_DELAY);
    return rx;
}

static void spi_write_byte(uint8_t b)
{
    uint8_t rx;
    HAL_SPI_TransmitReceive(&hspi3, &b, &rx, 1, HAL_MAX_DELAY);
}

/* -------------------------------------------------------------------------
 * Network_Init  — hardware reset + W5500 configuration.
 *
 * Returns true  if the W5500 responds correctly over SPI (version = 0x04).
 * Returns false if SPI is wired wrong or the chip is absent/broken.
 * ---------------------------------------------------------------------- */
bool Network_Init(void)
{
    /* 1. Hardware reset the W5500 (active-low RST pin) */
    HAL_GPIO_WritePin(ETH_RST_GPIO_Port, ETH_RST_Pin, GPIO_PIN_RESET);
    HAL_Delay(10);
    HAL_GPIO_WritePin(ETH_RST_GPIO_Port, ETH_RST_Pin, GPIO_PIN_SET);
    HAL_Delay(150);     /* W5500 internal PLL lock time ≤ 100 ms */

    /* 2. Register SPI I/O callbacks with the ioLibrary */
    reg_wizchip_cs_cbfunc(cs_select, cs_deselect);
    reg_wizchip_spi_cbfunc(spi_read_byte, spi_write_byte);

    /* 3. Verify SPI communication — VERSIONR is always 0x04 on W5500 */
    uint8_t ver = getVERSIONR();
    if (ver != W5500_VERSION) {
        /* SPI is not reaching the chip — check wiring */
        return false;
    }

    /* 4. Initialise TX / RX buffer sizes: 2 KB per socket × 8 sockets */
    uint8_t buf_sizes[2][8] = {
        {2, 2, 2, 2, 2, 2, 2, 2},   /* TX sizes in KB */
        {2, 2, 2, 2, 2, 2, 2, 2}    /* RX sizes in KB */
    };
    ctlwizchip(CW_INIT_WIZCHIP, (void *)buf_sizes);

    /* 5. Apply static network configuration */
    wiz_NetInfo netInfo = {
        .mac  = {0x02, 0x00, 0x00, 0x00, 0x00, 0x50},
        .ip   = {192, 168, 1,  50},
        .sn   = {255, 255, 255,  0},
        .gw   = {192, 168, 1,   1},
        .dns  = {  8,   8, 8,   8},
        .dhcp = NETINFO_STATIC
    };
    ctlnetwork(CN_SET_NETINFO, (void *)&netInfo);

    return true;
}

/* -------------------------------------------------------------------------
 * Network_ConnectBlocking — open a TCP socket and connect to the backend.
 *
 * Retries indefinitely (with a 2-second pause between attempts) so the
 * Nucleo keeps trying even if the backend isn't started first.
 * ---------------------------------------------------------------------- */
void Network_ConnectBlocking(void)
{
    for (;;)
    {
        /* Close any stale socket */
        close(TCP_SOCKET);
        HAL_Delay(10);

        /* Open a TCP socket on the local port */
        if (socket(TCP_SOCKET, Sn_MR_TCP, LOCAL_PORT, 0) != TCP_SOCKET) {
            HAL_Delay(2000);
            continue;
        }

        /* Attempt a blocking TCP connect */
        int8_t rc = connect(TCP_SOCKET, (uint8_t *)SERVER_IP, SERVER_PORT);
        if (rc == SOCK_OK) {
            s_line_len = 0;
            return;   /* Connected — back to caller */
        }

        /* Connect failed (timeout, refused, etc.) — wait and retry */
        close(TCP_SOCKET);
        HAL_Delay(2000);
    }
}

/* -------------------------------------------------------------------------
 * Protocol_SendLine — send one ASCII line followed by '\n'
 * ---------------------------------------------------------------------- */
bool Protocol_SendLine(const char *line)
{
    if (getSn_SR(TCP_SOCKET) != SOCK_ESTABLISHED) {
        return false;
    }

    uint16_t len = (uint16_t)strlen(line);
    if (len > 0) {
        if (send(TCP_SOCKET, (uint8_t *)line, len) < 0) {
            return false;
        }
    }

    /* Terminate the line */
    uint8_t nl = (uint8_t)'\n';
    return send(TCP_SOCKET, &nl, 1) > 0;
}

/* -------------------------------------------------------------------------
 * Protocol_Flush — no buffering in the ioLibrary; provided for symmetry
 * ---------------------------------------------------------------------- */
void Protocol_Flush(void)
{
    /* ioLibrary sends are synchronous — nothing to do */
}

/* -------------------------------------------------------------------------
 * Network_Poll — receive bytes, buffer lines, dispatch to protocol layer
 * ---------------------------------------------------------------------- */
void Network_Poll(void)
{
    uint8_t status = getSn_SR(TCP_SOCKET);

    /* Auto-reconnect if the connection dropped */
    if (status == SOCK_CLOSED || status == SOCK_CLOSE_WAIT) {
        close(TCP_SOCKET);
        Network_ConnectBlocking();
        return;
    }

    if (status != SOCK_ESTABLISHED) {
        return;
    }

    /* How many bytes are waiting in the W5500 RX buffer? */
    int32_t available = getSn_RX_RSR(TCP_SOCKET);
    if (available <= 0) {
        return;
    }

    /* Read one byte at a time, accumulate into line buffer */
    while (available-- > 0) {
        uint8_t byte;
        if (recv(TCP_SOCKET, &byte, 1) <= 0) {
            break;
        }

        if (byte == (uint8_t)'\n' || byte == (uint8_t)'\r') {
            /* End of line — dispatch if non-empty */
            if (s_line_len > 0) {
                s_line_buf[s_line_len] = '\0';
                Protocol_ProcessLine(s_line_buf);
                s_line_len = 0;
            }
        } else if (s_line_len < (LINE_BUF_SIZE - 1U)) {
            s_line_buf[s_line_len++] = (char)byte;
        }
        /* else: line too long — silently discard the extra byte */
    }
}
