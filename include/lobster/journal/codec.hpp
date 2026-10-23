#pragma once

/// \file codec.hpp
/// Line-oriented text encoding for commands and events.
///
/// The command format is the journal format: a journal is a sequence of
/// command lines, and replaying it through a fresh engine reproduces the
/// exact same event stream and book. The grammar is intentionally tiny and
/// whitespace-separated so journals are diff-able and hand-editable:
///
///   # comment                       (blank lines are ignored too)
///   NEW <id> <account> BUY|SELL LIMIT|MARKET <price> <qty> GTC|IOC|FOK [POST_ONLY]
///   CANCEL <id>
///   REPLACE <id> <price> <qty>
///
/// Prices are integer ticks. MARKET orders must carry price 0.

#include <optional>
#include <string>
#include <string_view>

#include "lobster/core/expected.hpp"
#include "lobster/engine/commands.hpp"
#include "lobster/engine/events.hpp"

namespace lobster::journal {

/// Parses one journal line. Returns nullopt for blank and comment lines.
/// Error: kParseError with a message naming the offending token.
[[nodiscard]] Expected<std::optional<Command>> parse_command(std::string_view line);

/// Formats a command as a single journal line (no trailing newline).
/// parse_command(format_command(c)) == c for every valid command.
[[nodiscard]] std::string format_command(const Command& command);

/// Formats an event as a single human-readable line, prefixed by its
/// sequence number, e.g. "4 TRADE 2 1 BUY 100 10".
[[nodiscard]] std::string format_event(const Event& event);

}  // namespace lobster::journal
