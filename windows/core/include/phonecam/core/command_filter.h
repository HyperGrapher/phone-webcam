// SPDX-License-Identifier: MIT
#pragma once
#include <string>
#include <vector>

namespace phonecam {

/// Command palette search: every space-separated word of `query` must appear in `label`
/// (case-insensitive, ASCII letters). An empty query matches everything.
bool command_matches(const std::string& query, const std::string& label);

/// Indices of the labels that match `query`, in their original order.
std::vector<int> filter_commands(const std::string& query, const std::vector<std::string>& labels);

}  // namespace phonecam
