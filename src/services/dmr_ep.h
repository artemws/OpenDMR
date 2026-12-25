/*!!
 * DMR Enhanced Privacy (ARC4, 40-bit key): the cipher and the on-air fields, no OS, no hardware, also built on the PC
 * (tests/firmware/dmr_ep_test.c). License: as the rest of OpenDMR (see LICENSE).
 *
 * Two flavours, both XOR a keystream into the 49 vocoder bits of each AMBE+2 frame (before the FEC, after it on
 * receive: ambe_decode_frame() / ambe_encode_frame() of vocoder/c/ambe give and take those 49 bits):
 *
 *   DMR_EP_ARC4         Motorola / DMR Association "Enhanced Privacy": PI header MFID 0x10, ALG 0x21. RC4 over
 *                       key (5 bytes) || MI (4 bytes), the first 256 output bytes dropped, then 7 bytes a frame
 *                       (the 49 bits and 7 unused), 18 frames a superframe; the MI steps by an LFSR every superframe.
 *   DMR_EP_ARC4_HYTERA  Hytera "Enhanced": PI header MFID 0x68, ALG 0x02, a 40-bit MI. RC4 over the key alone, no
 *                       drop, each output byte XOR key[i % 5] XOR MI[i % 5]; the 49 bits of each frame follow
 *                       each other (nothing skipped).
 *
 * SOURCES, READ THIS: neither is in a public specification (Motorola's is under NDA; see also US 8,422,679). The
 * formats here were taken from what the community found on the air (the behaviour of DSD-FME's decoder, studied as a
 * description of the format only: none of its code is here) and the keystream, MI steps, IV fields and checksums are
 * checked against that behaviour in tests/firmware/test_dmr_ep.py; the IV, burst F field and PI header facts are also
 * those RadioFoundry (MIT) measured on air for AES-256 on the same chip (docs/spec/dmr-voice.md 5.1). They have NOT been checked against a Motorola or
 * a Hytera radio: do that before relying on any of it (docs/dmr-ep.md).
 */
#ifndef DMR_EP_H
#define DMR_EP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DMR_EP_KEY_BYTES 5
#define DMR_EP_FRAMES    18   // AMBE frames in a voice superframe: 6 bursts of 3
#define DMR_EP_KS_BYTES  126  // the most a superframe uses (ARC4: 18 x 7; Hytera: 111)

enum { DMR_EP_NONE = 0, DMR_EP_ARC4, DMR_EP_ARC4_HYTERA };

#define DMR_EP_MFID_ARC4   0x10
#define DMR_EP_ALG_ARC4    0x21  // the PI header's algorithm byte (0x01 also seen: a vendor without the 0x20 bit)
#define DMR_EP_MFID_HYTERA 0x68
#define DMR_EP_ALG_HYTERA  0x02

typedef struct {
    uint8_t alg;                 // DMR_EP_*
    uint8_t key[DMR_EP_KEY_BYTES];
    uint64_t mi;                 // this superframe's: 32 bits (ARC4), 40 (Hytera)
    uint8_t ks[DMR_EP_KS_BYTES]; // this superframe's keystream
} dmr_ep_t;

// Plain RC4: n bytes of keystream after dropping `drop`
void dmr_ep_rc4(const uint8_t *key, size_t key_len, size_t drop, uint8_t *out, size_t n);

// A call's first superframe: the key and the MI of the PI header (or of the embedded IV for a late entry)
void dmr_ep_init(dmr_ep_t *ep, uint8_t alg, const uint8_t key[DMR_EP_KEY_BYTES], uint64_t mi);
// The next superframe (after burst F): the MI stepped, the keystream made again. Call it also for a superframe
// that was lost, to stay in step
void dmr_ep_next_superframe(dmr_ep_t *ep);
// XOR frame 0..17 of the superframe's keystream into its 49 vocoder bits (one a byte, 0 / 1): encrypts and decrypts.
// The IV bits (dmr_ep_iv_embed()) are not special here
void dmr_ep_xor_frame(const dmr_ep_t *ep, unsigned frame, uint8_t d49[49]);

uint32_t dmr_ep_mi_next_arc4(uint32_t mi);
uint64_t dmr_ep_mi_next_hytera(uint64_t mi);

// The IV carried in the voice itself (a late entry's way in; the radios measured send it in every superframe): the
// NEXT superframe's MI (dmr_ep_mi_next_arc4() of this one's), in the last 4 of each frame's 49 bits (d49[45..48],
// d49[48] first; on air bits 71, 67, 63, 59 of the 72) of the 18 frames. 32 bits and a CRC-4 (x^4+x+1, inverted), cut
// in 3 words of 12 bits, the word of frame position k (0..2) a Golay (24,12) word sent a nibble a burst, A (top) to F.
// The radios' words differ from the plain code in parity bits 9 and 0 (golay_parity_air in dmr_ep.c; measured on AES
// calls: assumed the same for ARC4). iv_embed overwrites those bits (after the encryption); iv_extract takes either
// form, corrects 2 errors a word (3 of the plain form) and checks the CRC
void dmr_ep_iv_embed(uint32_t iv, uint8_t d49[DMR_EP_FRAMES][49]);
// The same one frame at a time (frame k 0..2 of burst 0..5 = A..F), as a transmitter has them: no superframe buffer
void dmr_ep_iv_embed_frame(uint32_t iv, unsigned burst, unsigned k, uint8_t d49[49]);
bool dmr_ep_iv_extract(const uint8_t d49[DMR_EP_FRAMES][49], uint32_t *iv);
// The same from the 18 nibbles (frame f's d49[48] << 3 | d49[47] << 2 | d49[46] << 1 | d49[45], as received, before the
// decryption): what a receiver keeps of a superframe instead of its 18 x 49 bits. max_errors (0 - 3) bits of a Golay word
// may be wrong: the receiver uses 1 (cheap; every superframe's IV of a clean signal reads), the tests 3
bool dmr_ep_iv_extract_nibbles(const uint8_t nib[DMR_EP_FRAMES], unsigned max_errors, uint32_t *iv);
uint8_t dmr_ep_crc4(uint32_t iv);

// Burst F's 32-bit embedded field of an encrypted over: the algorithm's low 3 bits and the key id, Hamming (15,11,3)
// coded, in every superframe, for a late entry. Another make of radio played the first superframe and then noise
// without it (RadioFoundry, on air). The first bit on air is bit 31. HR_C7000: its 4 bytes (bit 31 first) go to TX RAM
// 0x29..0x2C and VOICE_EMB_CTRL is 0 instead of 2, before the transmission starts
uint32_t dmr_ep_burst_f_field(uint8_t alg, uint8_t key_id);
// The field's algorithm (low 3 bits) and key id, one bit error in either copy of its rows corrected; false when none
bool dmr_ep_burst_f_decode(uint32_t field, uint8_t *alg, uint8_t *key_id);

// The PI header's 10 data bytes (its CRC-16 is the layer 2's):
//   [0] algorithm [1] MFID [2] key id [3..6] MI (Hytera: [3..7], 40 bits) [7..9] destination (Hytera: [8] spare,
//   [9] the checksum: the two's complement of the sum of [0..8])
typedef struct {
    uint8_t alg;     // DMR_EP_*
    uint8_t key_id;
    uint64_t mi;
    uint32_t dst;    // 24 bits (ARC4 only)
} dmr_ep_pi_t;

// false: not an Enhanced Privacy we do (another MFID or algorithm, or a Hytera checksum that is wrong)
bool dmr_ep_pi_parse(const uint8_t pi[10], dmr_ep_pi_t *out);
void dmr_ep_pi_build(const dmr_ep_pi_t *in, uint8_t pi[10]);

#endif
