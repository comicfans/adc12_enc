#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint16_t *ring;
  uint8_t *idx;
  uint16_t sent;
  uint8_t ch_num;
  uint8_t q_len;
  uint8_t next_ch;
  uint8_t seg_beg;
} adc12_encoder;

// byte_size / ch_num_max_16 must >= 10
void adc12_enc_init(adc12_encoder *enc, const uint8_t ch_num_max_16,
                    uint16_t *mem, const uint16_t bytes_min_ch_mul_10);

void adc12_enc_segment(adc12_encoder *enc);

typedef void (*adc12_enc_cb)(uint8_t const *, const uint16_t);

void adc12_enc_append(adc12_encoder *enc, const uint8_t ch_idx,
                      const uint16_t value, const adc12_enc_cb callback);

#ifdef __cplusplus
}
#endif
