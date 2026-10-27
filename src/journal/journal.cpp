#include "lobster/journal/journal.hpp"

#include <istream>
#include <ostream>
#include <string>

#include "lobster/journal/codec.hpp"

namespace lobster::journal {

Expected<void> JournalWriter::append(const Command& command) {
  if (!*out_) return fail(ErrorCode::kIoError, "journal stream is not writable");
  *out_ << format_command(command) << '\n';
  if (!*out_) return fail(ErrorCode::kIoError, "write to journal failed");
  ++written_;
  return {};
}

Expected<void> JournalWriter::flush() {
  out_->flush();
  if (!*out_) return fail(ErrorCode::kIoError, "flush of journal failed");
  return {};
}

void EventPrinter::on_event(const Event& event) { *out_ << format_event(event) << '\n'; }

Expected<ReplaySummary> replay(std::istream& in, MatchingEngine& engine) {
  ReplaySummary summary;
  std::string line;
  while (std::getline(in, line)) {
    ++summary.lines;
    auto parsed = parse_command(line);
    if (!parsed) {
      return fail(ErrorCode::kParseError,
                  "line " + std::to_string(summary.lines) + ": " + parsed.error().message);
    }
    if (!parsed->has_value()) continue;
    ++summary.commands;
    if (!engine.execute(**parsed)) ++summary.rejected;
  }
  if (in.bad()) return fail(ErrorCode::kIoError, "read error after line " +
                                                     std::to_string(summary.lines));
  return summary;
}

}  // namespace lobster::journal
