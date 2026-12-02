/**
 * @file secrets.example.h (ESP32 gateway) — TEMPLATE, ne ide u git.
 *
 *     cp secrets.example.h secrets.h
 *
 * HMAC_KEY mora biti bajt-po-bajt identičan sa:
 *   - firmware/stm32-detector/Core/Inc/secrets.h
 *   - backend/.env  (EIDS_HMAC_KEY)
 *
 * Mrežni parametri: WT32-ETH01 (LAN8720, statična/IP adresa rutinga).
 */

#ifndef EIDS_ESP32_SECRETS_H
#define EIDS_ESP32_SECRETS_H

/* ---- deljeni ključ (ISTI kao na STM32 i u backend .env) ---- */
#define HMAC_KEY "<ZAMENI-ME-ISTIM-KLJUCEM-NA-SVE-TRI-STRANE>"

/* ---- Go backend ---- */
#define BACKEND_EVENTS_URL    "http://192.168.0.10:8080/api/events"
#define BACKEND_HEARTBEAT_URL "http://192.168.0.10:8080/api/heartbeat"
#define BACKEND_AUTH_TOKEN    ""          // opciono; prazno = bez X-EIDS-Token

/* Ethernet parametri (ETH_PHY_*) se NE navode ovde: variant wt32-eth01
   (variants/wt32-eth01/pins_arduino.h) već definiše ETH_PHY_ADDR=1,
   ETH_PHY_POWER=16, ETH_PHY_MDC=23, ETH_PHY_MDIO=18, ETH_PHY_TYPE i
   ETH_CLK_MODE — ETH.begin() ih koristi automatski. */

/* ---- serijski link ka STM32 (USART2: PA2=TX -> IO32) ---- */
#define LINK_BAUD      115200            // MORA biti isti kao huart2.Init.BaudRate
#define LINK_RX_PIN    32                // GPIO32 (Serial2 RX)
#define DEBUG_BAUD     115200            // Serial ka računaru (FTDI)

/* ---- heartbeat ---- */
#define HEARTBEAT_PERIOD_MS 10000

#endif /* EIDS_ESP32_SECRETS_H */
