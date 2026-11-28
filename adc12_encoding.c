#include "adc12_encoding.h"
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
// for any channel, pending elements won't exceed 3 (plus 1 prev value)
static const int RING_MIN_BUFFER_SIZE = 4;

static const int RING_MAX_BUFFER_SIZE = (1 << 6) - 1;

static const int RING_IDX_BEGIN_OFFSET = 1;

static const int LOW_6BIT = 0x3F;
static const int HIGH_2BIT = 0xC0;

void adc12_enc_init(adc12_encoder *enc, const uint8_t ch_num_max_16,
                    uint16_t *mem, const uint16_t bytes_min_ch_mul_10) {

  assert(ch_num_max_16 <= 16);

  // clang-format off
  // memory is used as follows:
  // (element stay in row is continuous)
  //
  //
  // ch0 ring buf, ch1 ring buf, ch2 ring buf
  // ...
  // ch0 prev_idx,end_idx,     ch1 prev_idx,end_idx ......     chn prev_idx,end_idx       per-channel queue index, idx low 6 bit is idx, two high 2 bit is current state
  //
  //
  //
  //                   prev_idx , 
  //                   v
  // ring contents:  _ p B _ _ _ E _ _ 
  //                      
  //                     ^       ^
  //                   first    end  [B, E) is unsent data (pending)
  //                  pending                 prev before B is sent
  //
  //at first, queue as       prev=end : no prev element, no pending
  //after first value pushed prev<end : always has prev element, pending might be empty
  // clang-format on

  static const int CHANNEL_HEADER_OFFSET = 2;

  enc->ch_num = ch_num_max_16;
  enc->ring = mem;
  enc->idx = (uint8_t *)(mem + RING_MIN_BUFFER_SIZE * ch_num_max_16);

  static const int PREV_END_IDX_SIZE = 2;
  enc->q_len = MIN((bytes_min_ch_mul_10 - PREV_END_IDX_SIZE) / sizeof(uint16_t),
                   RING_MAX_BUFFER_SIZE);

  assert(enc->q_len >= RING_MIN_BUFFER_SIZE);
  assert(enc->q_len <= RING_MAX_BUFFER_SIZE);

  // fill queue as 0xFF, index all as zero
  memset(enc->idx, 0, PREV_END_IDX_SIZE * ch_num_max_16);
  memset(enc->ring, 0xFF, sizeof(uint16_t) * ch_num_max_16 * enc->q_len);

  enc->seg_beg = 1;
  enc->next_ch = 0;
}

static void callback_full(const adc12_enc_cb callback, const uint16_t value) {}

static void callback_33(const adc12_enc_cb callback, const uint16_t prev,
                        const uint16_t v0, const uint16_t v1) {}

static void callback_4433(const adc12_enc_cb callback, const uint16_t prev,
                          const uint16_t v0, const uint16_t v1,
                          const uint16_t v2, const uint16_t v3) {}

static void callback_554(const adc12_enc_cb callback, const uint16_t prev,
                         const uint16_t v0, const uint16_t v1,
                         const uint16_t v2) {}

int check_channel(const adc12_encoder *enc, const uint8_t ch_idx) {

  uint8_t *idx = enc->idx + ch_idx * 2;

  const int ring_begin = idx[0] & LOW_6BIT;
  const int ring_end = idx[1] & LOW_6BIT;

  const int pending_length = (ring_end + enc->q_len - ring_begin) % enc->q_len;

  return 1;
}

enum VALUE_DELTA {
  FIT_33 = 0,
  FIT_4433 = 1,
  FIT_554 = 2,
  FULL = 3,
};

typedef struct {
  uint16_t *ring_buffer;
  uint8_t *idx;
  uint8_t ring_prev;
  uint8_t ring_end;
  uint8_t pending_length;
  uint8_t q_len;
  enum VALUE_DELTA value_delta;
} ch_info;

static ch_info ch_get_info(const adc12_encoder *enc, const uint8_t ch_idx) {
  // invariant: any channel ring buffer won't exceed 4 elements (begin->end <=3,
  // last sent =1)

  assert(ch_idx <= enc->ch_num);

  ch_info ret;

  ret.ring_buffer = enc->ring + ch_idx;

  ret.idx = enc->idx + ch_idx * 2;
  ret.ring_prev = ret.idx[0] & LOW_6BIT;
  ret.ring_end = ret.idx[1] & LOW_6BIT;
  ret.pending_length = ((ret.ring_end & LOW_6BIT) + enc->q_len -
                        (ret.ring_prev & LOW_6BIT) - RING_IDX_BEGIN_OFFSET) %
                       enc->q_len;
  ret.q_len = enc->q_len;

  assert(ret.pending_length + RING_IDX_BEGIN_OFFSET < enc->q_len);
  // 0b1100 0000   = 3 * 2^6 = 192
  ret.value_delta = ((ret.idx[0] & HIGH_2BIT) >> 6) | ((ret.idx[1]) >> 4);

  return ret;
}

static void ch_info_pop(ch_info *info, uint8_t count) {

  assert(count <= info->pending_length);

  info->ring_prev = (info->ring_prev + count) % info->q_len;
}

static void ch_info_commit(ch_info *info) {}

// append value to ring_buffer, but only update info (without written to actual
// mem)
static void ch_info_push(ch_info *info, const uint16_t value) {
  assert(info->pending_length + RING_IDX_BEGIN_OFFSET <= info->q_len);
  info->ring_buffer[info->ring_end] = value;
  info->ring_end = (info->ring_end + 1) % info->q_len;
}

static int delta_bit_width(const uint16_t v0, const uint16_t v1) {
  const int delta = v1 - v0;

  const static int check_range[3] = {
      4,  // 3 bit for [-4,  4)
      8,  // 4 bit for [-8,  8)
      16, // 5 bit for [-16, 16)
  };

  const static int BIT_WIDTH_OFFSET = 3;
  for (int i = 0; i < sizeof(check_range) / sizeof(check_range[0]); ++i) {
    if (delta >= -check_range[i] && delta < check_range[i]) {
      return i + BIT_WIDTH_OFFSET;
    }
  }

  return INT_MAX;
}

static uint16_t ch_get_pending(ch_info *info, int8_t idx) {
  assert(((idx == -1) && (info->ring_prev != info->ring_end)) ||
         (idx < info->pending_length));

  return info->ring_buffer[(info->ring_prev + idx + RING_IDX_BEGIN_OFFSET) %
                           info->q_len];
}

static uint8_t ch_avail(ch_info *info) {
  assert(info->q_len - info->pending_length - RING_IDX_BEGIN_OFFSET >= 0);
  return info->q_len - info->pending_length - RING_IDX_BEGIN_OFFSET;
}

static enum VALUE_DELTA delta_of_head(ch_info *info) {
  //
}

static int try_write_33(ch_info *info, adc12_enc_cb callback,
                        const uint16_t value) {

  const uint16_t prev = ch_get_pending(info, -1);
  const uint16_t pending_head = ch_get_pending(info, 0);

  if (info->pending_length >= 2) {
    // head 2 elements fit 33
    callback_33(callback, prev, pending_head, ch_get_pending(info, 1));
    ch_info_pop(info, 2);
    ch_info_push(info, value);
    info->value_delta = delta_of_head(info);
    ch_info_commit(info);
    return 2;
  }

  assert(info->pending_length == 1);

  const int delta_width = delta_bit_width(pending_head, value);
  // prev + head exist, they fit 33,
  if (delta_width == 3) {
    callback_33(callback, prev, pending_head, value);
    ch_info_push(info, value);
    assert(info->pending_length == 2);
    ch_info_pop(info, 2);
    info->value_delta = FIT_33;
    ch_info_commit(info);
    return 2;
  }

  if (delta_width > 5) {
    // can't construct a FIT_33 with previous elements in queue
    callback_full(callback, ch_get_pending(info, 0));
    ch_info_pop(info, 1);
    ch_info_push(info, value);
    info->value_delta = delta_of_head(info);
    ch_info_commit(info);
    return 1;
  }

  // now we know that prev+head FIT33, but head + new_value not FIT_33
  if (delta_width == 4) {
    // fallback to FIT_4433
    info->value_delta = FIT_4433;
    return 0;
  }

  assert(delta_width == 5);
  // fallback to FIT_554
  info->value_delta = FIT_554;
  return 0;
}

static int try_write_4433(ch_info *info, adc12_enc_cb callback,
                          const uint16_t value) {

  const uint16_t prev = ch_get_pending(info, -1);
  uint16_t v4[4];

  for (int i = 0; i < MIN(info->pending_length, 4); ++i) {
    v4[i] = ch_get_pending(info, i);
  }

  assert(info->pending_length > 0);

  if (info->pending_length >= 4) {
    callback_4433(callback, prev, v4[0], v4[1], v4[2], v4[3]);
    ch_info_pop(info, 4);
    ch_info_push(info, value);
    info->value_delta = delta_of_head(info);
    ch_info_commit(info);
    return 4;
  }

  assert(info->pending_length < 4);

  // we have at least one
  static const int COMPARE_BITS[] = {4, 4, 3, 3};

  const int compare_bits = COMPARE_BITS[info->pending_length];

  const int delta_bits =
      delta_bit_width(ch_get_pending(info, info->pending_length - 2), value);

  if (delta_bits <= compare_bits) {
    // can be added as part of 4433
    ch_info_push(info, value);
    if (info->pending_length < 4) {
      ch_info_commit(info);
      return 0;
    }
    assert(info->pending_length == 4);
    callback_4433(callback, prev, v4[0], v4[1], v4[2], value);
    ch_info_pop(info, 4);
    ch_info_commit(info);
    return 4;
  }

  // can't be added as part of 4433
  //
  //
  if (info->pending_length == 3) {
    // existing 4433 should be always be possible to fallback to
    // 554 because 554 every number delta is wider than
    // corresponding position
    callback_554(callback, prev, v4[0], v4[1], v4[2]);
    ch_info_pop(info, 4);
    ch_info_push(info, value);
    info->value_delta = (delta_bits <= 5 ? (delta_bits - 3) : FULL);
    ch_info_commit(info);
    return 3;
  }

  assert(info->pending_length < 3);

  static const int COMPARE_BITS_554[] = {5, 5, 4};
  if (delta_bits < COMPARE_BITS_554[info->pending_length]) {
    // can fallback to 554
    ch_info_push(info, value);
    if (info->pending_length == 3) {
      callback_554(callback, prev, v4[0], v4[1], value);
      ch_info_pop(info, 3);
      info->value_delta = FIT_33;
      ch_info_commit(info);
      return 3;
    }
    info->value_delta = FIT_554;
    assert(info->pending_length < 3);
    ch_info_commit(info);
    return 3;
  }
  // can't fallback to 554
  callback_full(callback, v4[0]);
  ch_info_pop(info, 1);
  ch_info_push(info, value);
  info->value_delta = delta_of_head(info);
  ch_info_commit(info);
  return 1;
}

static uint32_t try_write_554(ch_info *info, adc12_enc_cb callback,
                              const uint16_t value) {
  const uint16_t prev = ch_get_pending(info, -1);
  uint16_t v3[3];

  for (int i = 0; i < MIN(info->pending_length, 3); ++i) {
    v3[i] = ch_get_pending(info, i);
  }
  if (info->pending_length >= 3) {
    callback_554(callback, prev, v3[0], v3[1], v3[2]);
    ch_info_push(info, value);
    info->value_delta = delta_of_head(info);
    ch_info_commit(info);
    return 3;
  }

  assert(info->pending_length < 3);
  assert(info->pending_length > 0);
  const int COMPARE_BITS[] = {5, 5, 4};

  const int delta_bits =
      delta_bit_width(ch_get_pending(info, info->pending_length - 2), value);

  if (delta_bits > COMPARE_BITS[info->pending_length]) {
    // can't be part of 554
    callback_full(callback, v3[0]);
    ch_info_pop(info, 1);
    ch_info_push(info, value);
    info->value_delta = delta_of_head(info);
    ch_info_commit(info);
    return 1;
  }

  // can be part of 554
  ch_info_push(info, value);

  if (info->pending_length < 3) {
    return 0;
  }

  assert(info->pending_length == 3);
  callback_554(callback, prev, v3[0], v3[1], value);
  ch_info_pop(info, 3);
  info->value_delta = FIT_33;
  ch_info_commit(info);
  return 3;
}

static uint32_t interlaced_ch_process(adc12_encoder *enc, ch_info *info,
                                      const uint16_t value,
                                      const adc12_enc_cb callback) {

  // channel before this already sent (or pending , can't determine which
  // encode to use)

  // send this channel data, or do pending

  if (enc->seg_beg && (info->pending_length == 0)) {
    callback_full(callback, value);
    ch_info_push(info, value);
    info->value_delta = FIT_33;
    ch_info_commit(info);
    return 1;
  }

  if (enc->seg_beg) {
    assert(info->pending_length > 0);
    callback_full(callback, ch_get_pending(info, 0));
    ch_info_pop(info, 1);
    ch_info_push(info, value);
    info->value_delta = delta_of_head(info);
    // one value popped , must have root for pending
    ch_info_commit(info);
    return 1;
  }

  assert(enc->seg_beg == 0);
  if (info->pending_length == 0) {
    ch_info_push(info, value);
    assert(info->value_delta == FIT_33);
    return 0;
  }

  assert(info->pending_length > 0);
  // check value delta state

  // value_delta is only applied to head
  switch (info->value_delta) {
  case FULL: {
    callback_full(callback, ch_get_pending(info, 0));
    ch_info_pop(info, 1);
    ch_info_push(info, value);
    info->value_delta = delta_of_head(info);
    ch_info_commit(info);
    return 1;
  }
  case FIT_33: {
    return try_write_33(info, callback, value);
  }

  case FIT_4433: {
    // 4433

    return try_write_4433(info, callback, value);
  }
  case FIT_554: {
    return try_write_554(info, callback, value);
  }
  }
  __builtin_unreachable();
}

static uint32_t adc12_enc_try(ch_info *info, adc12_enc_cb callback) {

  if (info->pending_length == 0) {
    return 0;
  }

  static const int PATTERN_LENGTH[] = {2, 4, 3, 1};

  if (info->pending_length < PATTERN_LENGTH[info->value_delta]) {
    return 0;
  }
  // can write
  switch (info->value_delta) {
  case FIT_33: {
    callback_33(callback, ch_get_pending(info, -1), ch_get_pending(info, 0),
                ch_get_pending(info, 1));
    return 2;
  }
  case FIT_4433: {
    callback_4433(callback, ch_get_pending(info, -1), ch_get_pending(info, 0),
                  ch_get_pending(info, 1), ch_get_pending(info, 2),
                  ch_get_pending(info, 2));
    return 4;
  }
  case FIT_554: {
    callback_554(callback, ch_get_pending(info, -1), ch_get_pending(info, 0),
                 ch_get_pending(info, 1), ch_get_pending(info, 2));
    return 3;
  }
  case FULL: {
    callback_full(callback, ch_get_pending(info, 0));
    return 1;
  }
  }
  __builtin_unreachable();
}

static void adc12_enc_drain(adc12_encoder *enc, uint8_t ch_idx,
                            const adc12_enc_cb callback) {}

void adc12_enc_segment(adc12_encoder *enc, int ch_idx) {
  if (ch_idx < 0) {
    // regular restart
  }
  // that ch is full
}

void adc12_enc_append(adc12_encoder *enc, const uint8_t ch_idx,
                      const uint16_t value, const adc12_enc_cb callback) {

  ch_info new_value_info = ch_get_info(enc, ch_idx);
  if (enc->next_ch == ch_idx) {

    int last_sent = enc->sent;
    int res = interlaced_ch_process(enc, &new_value_info, value, callback);
    while (res != 0) {
      enc->sent += res;
      enc->next_ch = (enc->next_ch + 1) % enc->ch_num;

      if ((enc->next_ch == 0) && (enc->sent < last_sent)) {
        adc12_enc_segment(enc, -1);
        last_sent = enc->sent;
      }

      ch_info info = ch_get_info(enc, enc->next_ch);
      res = adc12_enc_try(&info, callback);
    }

    return;
  }

  // not the next expected channel

  if (ch_avail(&new_value_info) > 0) {
    ch_info_push(&new_value_info, value);
    return;
  }

  // no space to store new value, need to flush
  adc12_enc_segment(enc, ch_idx);
  adc12_enc_drain(enc, ch_idx, callback);
}
