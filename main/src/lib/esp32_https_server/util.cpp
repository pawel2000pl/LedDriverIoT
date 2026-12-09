#include "util.hpp"

namespace httpsserver {

uint32_t parseUInt(std::string const &s, uint32_t max) {
  uint32_t i = 0; // value

  // Check sign
  size_t x = 0;
  if (s[0]=='+') {
    x = 1;
  }

  // We device max by 10, so we can check if we would exceed it by the next *10 multiplication
  max/=10;

  // Convert by base 10
  for(; x < s.size(); x++) {
    char c = s[x];
    if (i < max) {
      if (c >= '0' && c<='9') {
        i = i*10 + (c-'0');
      } else {
        break;
      }
    } else {
      return max;
    }
  }

  return i;
}

int32_t parseInt(std::string const &s) {
  uint32_t max = 0x7fffffff;
  if (s[0]=='-') {
    return -1 * parseUInt(s.substr(1,max));
  }
  return parseUInt(s,max);
}

std::string intToString(int i) {
  char c[12];
  int len = snprintf(c, sizeof(c), "%d", i);
  return std::string(c, len > 0 ? len : 0);
}

bool parseContentLength(std::string const &s, uint32_t &value) {
  if (s.empty() || s.size() > 10) {
    return false;
  }
  uint64_t v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') {
      return false;
    }
    v = v * 10 + (c - '0');
  }
  if (v > 0xffffffffULL) {
    return false;
  }
  value = (uint32_t)v;
  return true;
}

}

static int hexValue(char c) {
  if ('0' <= c && c <= '9') return c - '0';
  if ('A' <= c && c <= 'F') return c - 'A' + 10;
  if ('a' <= c && c <= 'f') return c - 'a' + 10;
  return -1;
}

std::string urlDecode(std::string input) {
  std::string output;
  output.reserve(input.size());
  const size_t size = input.size();
  for (size_t i = 0; i < size; i++) {
    char c = input[i];
    if (c == '+') {
      output += ' ';
    } else if (c == '%' && i + 2 < size) {
      int hi = hexValue(input[i + 1]);
      int lo = hexValue(input[i + 2]);
      if (hi >= 0 && lo >= 0 && (hi | lo) != 0) {
        output += (char)(hi * 16 + lo);
        i += 2;
      } else {
        output += c;
      }
    } else {
      output += c;
    }
  }
  return output;
}
