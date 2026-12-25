/*
 * DMR Enhanced Privacy (ARC4): the receiver's state between the HR_C7000 engine (hr_c7000.c) and the cipher
 * (services/dmr_ep.c, docs/dmr-ep.md). License: as the rest of OpenDMR (see LICENSE).
 *
 * Receive: the LC (dmrEpRxLc) and the PI header (dmrEpRxPiHeader) are told from the interrupt; the foreground gives every
 * voice burst taken from the radio to dmrEpRxBurst(), which decrypts it in place, or says to play nothing.
 */
#ifndef DMR_EP_GLUE_H
#define DMR_EP_GLUE_H

#include <stdbool.h>
#include <stdint.h>

#define DMR_EP_KEY_SLOTS 8

// The keys are in the codeplug: the custom data block CUSTOM_DATA_TYPE_DMR_KEYS (the CPS writes it, js/codeplug/ep_keys.js),
// 132 bytes: version 1, 3 reserved, then DMR_EP_KEY_SLOTS records of 16 bytes: the algorithm (0: empty; 1: DMR_EP_ARC4;
// 2: DMR_EP_ARC4_HYTERA), the key id, the key (5 bytes), a name (9 ASCII). A DMR channel names the slot it transmits with
// (codeplug_channel_ep_slot()). They are read once, at the first use after the start (the radio restarts after a write)
#define DMR_EP_KEYS_BLOCK_LENGTH (4 + (DMR_EP_KEY_SLOTS * 16))

// The block's bytes -> the slots (a bad version or length: none; a record with another algorithm: an empty slot)
bool dmrEpKeysFromBlock(const uint8_t *block, uint32_t length);
// The codeplug's block read again: false when there is none
bool dmrEpKeysLoad(void);
// There is a block in the codeplug (a CPS that never wrote keys leaves none, and the channels' key bits mean nothing)
bool dmrEpKeysConfigured(void);
// A slot's key (the transmitter): false when the slot is empty
bool dmrEpKeyForSlot(unsigned slot, uint8_t *alg, uint8_t *key_id, uint8_t key[5]);

// A key set from the code (a test, a debug command): the slot of that algorithm and id, else a free one
bool dmrEpKeySet(uint8_t alg, uint8_t key_id, const uint8_t key[5]);
void dmrEpKeyClearAll(void);

// A new call received (the engine's RX start)
void dmrEpRxReset(void);
// A valid LC (voice LC header or embedded): FID 0x10 and the privacy bit of the service options mark an encrypted call
void dmrEpRxLc(const uint8_t *lc);
// A valid PI header (data type 0): its 10 data bytes. From the interrupt: only stores, the foreground uses it
void dmrEpRxPiHeader(const uint8_t *pi10);
// An encrypted call is on (what the engine must not play as it is)
bool dmrEpRxIsEncrypted(void);
// The transmission now going out (set by dmrEpNoteTx at its start): read only while actually transmitting
// (radio_is_transmitting()); meaningless, and not read, once it has ended
bool dmrEpTxIsEncrypted(void);
// One voice burst (3 frames, 27 bytes) of burst number seq 1..6 (A..F), from the radio (not the silence the engine
// makes): decrypted in place. false: encrypted and no key / no MI yet / not ours: play nothing
bool dmrEpRxBurst(uint8_t burst[27], uint8_t seq);
// Burst F's 4 embedded bytes (an encrypted call's: the algorithm and key id, docs/dmr-ep.md), for a call whose PI header was
// missed: with the IV of the voice they let the receiver join (late entry)
void dmrEpRxField(const uint8_t frag[4]);

// Diagnostics / CLI "state ep"
typedef struct {
    uint32_t encrypted_calls;
    uint32_t lc_count;
    uint8_t lc_last[3];           // FLCO, FID, service options of the last LC
    uint32_t pi_count;
    uint32_t pi_ours;
    uint32_t pi_no_key;
    uint32_t field_ok;            // burst F fields of an encrypted call read / not read
    uint32_t field_bad;
    uint32_t iv_ok;               // superframes whose IV (in the voice's last bits) read, whole
    uint32_t iv_bad;              // ... complete, and did not read
    uint32_t iv_match;            // ... and the MI we step to was that one
    uint32_t iv_resync;           // ... and two in a row said our MI had strayed: set again
    uint32_t late_entries;        // calls joined from the voice alone (no PI header)
    uint32_t ready_calls;         // encrypted calls the receiver got a cipher for (PI header or late entry)
    uint32_t keys_read_ok;        // reads of the codeplug's key block that worked / failed
    uint32_t keys_read_failed;
    uint32_t tx_encrypted;        // transmissions: encrypted, in the clear because the channel names no key slot, in the clear
    uint32_t tx_clear_no_slot;    // because the slot it names has no key
    uint32_t tx_clear_no_key;
    int8_t tx_last_slot;          // the slot of the last transmission's channel (-1: none)
    uint8_t pi_last[10];          // the last PI header's 10 bytes, as the chip gave them
    uint32_t bursts_decrypted;
    uint32_t bursts_muted;        // of an encrypted call, played as silence
    uint32_t rx_ints;             // bursts the chip reported (the receive interrupt, before any filter of ours)
    uint32_t rx_voice;            // ... voice bursts
    uint32_t rx_emb_pi;           // ... with bit 17 of RX_TYPE_INFO set (the engine drops those: hr_c7000.c)
    uint32_t data_ok[16];         // data bursts by data type, CRC good / bad
    uint32_t data_bad[16];
} dmr_ep_stats_t;

const volatile dmr_ep_stats_t *dmrEpStats(void);
void dmrEpStatsClear(void);
// A transmission starts: the channel's key slot (-1: none) and whether it is encrypted
void dmrEpNoteTx(int slot, bool encrypted);
// A burst came from the chip, first thing in the receive interrupt: a data burst (its data type: 0 PI header, 1 voice LC
// header, 2 terminator ...) or voice, if the chip's CRC held, and bit 17 of RX_TYPE_INFO
void dmrEpNoteRx(bool is_data, uint8_t data_type, bool crc_ok, bool emb_pi);
// The current call, for "state ep": encrypted / key found and MI known / the key's algorithm and id / its MI
void dmrEpCallInfo(bool *encrypted, bool *ready, uint8_t *alg, uint8_t *key_id, uint32_t *mi);

#endif
