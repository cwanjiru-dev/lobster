#pragma once

/// \file journal.hpp
/// Command journaling and deterministic replay.

#include <cstddef>
#include <iosfwd>

#include "lobster/core/expected.hpp"
#include "lobster/engine/commands.hpp"
#include "lobster/engine/matching_engine.hpp"

namespace lobster::journal {

/// Appends commands to an output stream in the codec's text format.
/// Non-owning: the stream must outlive the writer.
class JournalWriter {
 public:
  explicit JournalWriter(std::ostream& out) noexcept : out_(&out) {}

  /// Writes one line. Error: kIoError if the stream is in a failed state.
  Expected<void> append(const Command& command);
  /// Flushes the underlying stream. Error: kIoError.
  Expected<void> flush();

  [[nodiscard]] std::size_t written() const noexcept { return written_; }

 private:
  std::ostream* out_;
  std::size_t written_{};
};

/// EventSink that writes format_event() lines to a stream. Non-owning.
class EventPrinter final : public EventSink {
 public:
  explicit EventPrinter(std::ostream& out) noexcept : out_(&out) {}
  void on_event(const Event& event) override;

 private:
  std::ostream* out_;
};

struct ReplaySummary {
  std::size_t lines{};     ///< Physical lines read, including comments.
  std::size_t commands{};  ///< Commands executed.
  std::size_t rejected{};  ///< Commands the engine rejected (not a replay failure).

  friend bool operator==(const ReplaySummary&, const ReplaySummary&) = default;
};

/// Feeds every command in `in` to `engine`, in order.
///
/// Engine rejections are part of normal operation and are only counted.
/// Malformed input stops the replay with kParseError ("line N: ...");
/// commands before the bad line have already been applied. A read failure
/// other than EOF yields kIoError.
[[nodiscard]] Expected<ReplaySummary> replay(std::istream& in, MatchingEngine& engine);

}  // namespace lobster::journal
