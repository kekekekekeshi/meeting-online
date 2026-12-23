// common/ring_buffer.h
// 线程安全环形缓冲（基于 std::deque）。maxItems>0 时溢出丢弃最旧数据，
// 用于音频采集/播放缓冲与每路远端流的播放缓冲。
#pragma once

#include <cstddef>
#include <deque>
#include <mutex>

template <typename T>
class RingBuffer {
public:
  explicit RingBuffer(std::size_t maxItems = 0) : max_(maxItems) {}

  // 写入 count 个；若超过 max_ 则丢弃最旧。返回写入个数。
  std::size_t write(const T* data, std::size_t count) {
    std::lock_guard<std::mutex> lk(mu_);
    for (std::size_t i = 0; i < count; ++i) {
      dq_.push_back(data[i]);
      if (max_ > 0 && dq_.size() > max_) dq_.pop_front();
    }
    return count;
  }
  // 读取最多 count 个；返回实际读取个数。
  std::size_t read(T* data, std::size_t count) {
    std::lock_guard<std::mutex> lk(mu_);
    std::size_t k = 0;
    while (k < count && !dq_.empty()) {
      data[k++] = dq_.front();
      dq_.pop_front();
    }
    return k;
  }
  std::size_t size() const {
    std::lock_guard<std::mutex> lk(mu_);
    return dq_.size();
  }
  bool empty() const {
    std::lock_guard<std::mutex> lk(mu_);
    return dq_.empty();
  }
  void clear() {
    std::lock_guard<std::mutex> lk(mu_);
    dq_.clear();
  }

private:
  mutable std::mutex mu_;
  std::deque<T> dq_;
  std::size_t max_ = 0;
};
