// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/decoder/AsyncDecoder.hpp"

#include "shdigi/decoder/PreviousPeriodDecodes.hpp"

#include "ShDigiDecoderCore.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace shdigi {

class AsyncDecoder::Impl {
 public:
  struct Job {
    DecodeRequest request;
    std::chrono::steady_clock::time_point submittedAt;
    std::promise<DecodeBatch> promise;
  };

  Impl(const std::size_t workerCount, const std::size_t maximumQueuedWindows)
      : maximumQueuedWindows_(maximumQueuedWindows) {
    if (workerCount == 0 || maximumQueuedWindows == 0) {
      throw std::invalid_argument("decoder worker and queue sizes must be positive");
    }
    workers_.reserve(workerCount);
    for (std::size_t index = 0; index < workerCount; ++index) {
      workers_.emplace_back([this] { run(); });
    }
  }

  ~Impl() { shutdown(); }

  std::optional<std::future<DecodeBatch>> submit(DecodeRequest request) {
    auto job = std::make_unique<Job>();
    job->request = std::move(request);
    job->submittedAt = std::chrono::steady_clock::now();
    auto future = job->promise.get_future();
    {
      std::lock_guard lock(mutex_);
      if (stopping_ || jobs_.size() >= maximumQueuedWindows_) return std::nullopt;
      jobs_.push_back(std::move(job));
    }
    condition_.notify_one();
    return future;
  }

  void shutdown() {
    std::deque<std::unique_ptr<Job>> cancelled;
    {
      std::lock_guard lock(mutex_);
      if (stopping_) return;
      stopping_ = true;
      cancelled.swap(jobs_);
    }
    for (auto& job : cancelled) {
      job->promise.set_value({.receiver = job->request.receiver,
                              .windowSequence = job->request.windowSequence,
                              .slotStartEpochNanoseconds =
                                  job->request.slotStartEpochNanoseconds,
                              .mode = job->request.mode,
                              .status = SHDIGI_DECODER_INVALID_ARGUMENT,
                              .candidatesExamined = 0,
                              .messages = {},
                              .error = "decoder shutdown"});
    }
    condition_.notify_all();
    for (auto& worker : workers_) {
      if (worker.joinable()) worker.join();
    }
  }

 private:
  void run() {
    NativeDecoder decoder;
    while (true) {
      std::unique_ptr<Job> job;
      {
        std::unique_lock lock(mutex_);
        condition_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
        if (stopping_ && jobs_.empty()) return;
        job = std::move(jobs_.front());
        jobs_.pop_front();
      }
      try {
        const auto startedAt = std::chrono::steady_clock::now();
        if (job->request.previousPeriodDecoding && job->request.previousPeriod.empty())
          job->request.previousPeriod = history_.stationsBefore(
              job->request.receiver, job->request.mode,
              job->request.slotStartEpochNanoseconds);
        auto batch = decoder.decode(job->request);
        history_.record(batch);
        const auto finishedAt = std::chrono::steady_clock::now();
        batch.queuedMilliseconds = std::chrono::duration<double, std::milli>(
            startedAt - job->submittedAt).count();
        batch.decodeMilliseconds = std::chrono::duration<double, std::milli>(
            finishedAt - startedAt).count();
        job->promise.set_value(std::move(batch));
      } catch (...) {
        job->promise.set_exception(std::current_exception());
      }
    }
  }

  const std::size_t maximumQueuedWindows_;
  std::mutex mutex_;
  std::condition_variable condition_;
  std::deque<std::unique_ptr<Job>> jobs_;
  std::vector<std::thread> workers_;
  PreviousPeriodDecodes history_;
  bool stopping_{false};
};

AsyncDecoder::AsyncDecoder(const std::size_t workerCount,
                           const std::size_t maximumQueuedWindows)
    : impl_(std::make_unique<Impl>(workerCount, maximumQueuedWindows)) {}

AsyncDecoder::~AsyncDecoder() = default;

std::optional<std::future<DecodeBatch>> AsyncDecoder::submit(
    DecodeRequest request) {
  return impl_->submit(std::move(request));
}

void AsyncDecoder::shutdown() { impl_->shutdown(); }

}  // namespace shdigi
