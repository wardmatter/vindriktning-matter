#pragma once

#include <stddef.h>
#include <stdint.h>

class Pm1006 {
public:
  bool push(uint8_t byte, uint16_t &pm25) {
    frame_[next_] = byte;
    next_ = (next_ + 1) % kFrameSize;
    if (count_ < kFrameSize) {
      ++count_;
    }

    // Try every alignment so a lost byte or bad checksum cannot swallow the next frame.
    if (count_ != kFrameSize || at(0) != 0x16 || at(1) != 0x11 || at(2) != 0x0B) {
      return false;
    }

    uint8_t sum = 0;
    for (uint8_t value : frame_) {
      sum += value;
    }
    if (sum != 0) {
      return false;
    }

    pm25 = (static_cast<uint16_t>(at(5)) << 8) | at(6);
    count_ = 0;
    return true;
  }

private:
  static constexpr size_t kFrameSize = 20;
  uint8_t frame_[kFrameSize]{};
  size_t next_ = 0;
  size_t count_ = 0;

  uint8_t at(size_t offset) const {
    return frame_[(next_ + offset) % kFrameSize];
  }
};
