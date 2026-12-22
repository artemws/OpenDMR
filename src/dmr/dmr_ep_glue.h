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
// One voice burst (3 frames, 27 bytes) of burst number seq 1..6 (A..F), from the radio (not the silence the engine
// makes): decrypted in place. false: encrypted and no key / no MI yet / not ours: play nothing
bool dmrEpRxBurst(uint8_t burst[27], uint8_t seq);

#endif
