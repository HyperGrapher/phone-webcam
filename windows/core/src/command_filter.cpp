// SPDX-License-Identifier: MIT
#include "phonecam/core/command_filter.h"

namespace phonecam {
namespace {
std::string lower(const std::string& s) {
  std::string r = s;
  for (char& c : r) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return r;
}
}  // namespace

bool command_matches(const std::string& query, const std::string& label) {
  const std::string l = lower(label), q = lower(query);
  std::size_t i = 0;
  while (i < q.size()) {
    while (i < q.size() && q[i] == ' ') ++i;
    std::size_t j = i;
    while (j < q.size() && q[j] != ' ') ++j;
    if (j > i && l.find(q.substr(i, j - i)) == std::string::npos) return false;
    i = j;
  }
  return true;
}

std::vector<int> filter_commands(const std::string& query, const std::vector<std::string>& labels) {
  std::vector<int> out;
  for (std::size_t i = 0; i < labels.size(); ++i) {
    if (command_matches(query, labels[i])) out.push_back(static_cast<int>(i));
  }
  return out;
}

}  // namespace phonecam
