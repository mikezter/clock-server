#pragma once

// Minimal HTTP/1.1 response handling for worker_sync, free of ESPHome and
// Arduino dependencies so a host test can feed it real Worker responses.

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace esphome {
namespace worker_sync {

// Value of header `name` (case-insensitive) in the header block raw[0, end), or "".
static inline std::string http_header(const std::string &raw, size_t end, const char *name) {
  const size_t n = strlen(name);
  size_t pos = raw.find("\r\n");
  while (pos != std::string::npos && pos < end) {
    const size_t line = pos + 2;
    const size_t eol = raw.find("\r\n", line);
    if (eol == std::string::npos || eol > end)
      break;
    if (eol - line > n && raw[line + n] == ':') {
      bool match = true;
      for (size_t i = 0; i < n && match; i++)
        match = tolower((unsigned char) raw[line + i]) == tolower((unsigned char) name[i]);
      if (match) {
        size_t v = line + n + 1;
        while (v < eol && raw[v] == ' ')
          v++;
        return raw.substr(v, eol - v);
      }
    }
    pos = eol;
  }
  return "";
}

static inline bool http_is_chunked(const std::string &raw, size_t end) {
  std::string te = http_header(raw, end, "transfer-encoding");
  for (auto &c : te)
    c = (char) tolower((unsigned char) c);
  return te.find("chunked") != std::string::npos;
}

// True once the whole response is in `raw` (so the connection can be closed
// without waiting for the server): Content-Length reached, or the last chunk
// of a chunked body seen. Without either, only the server's close tells.
static inline bool http_complete(const std::string &raw) {
  const size_t end = raw.find("\r\n\r\n");
  if (end == std::string::npos)
    return false;
  const size_t body = end + 4;
  if (http_is_chunked(raw, end))
    return raw.find("\r\n0\r\n\r\n", end) != std::string::npos || raw.compare(body, 5, "0\r\n\r\n") == 0;
  const std::string cl = http_header(raw, end, "content-length");
  return !cl.empty() && raw.size() - body >= (size_t) strtoul(cl.c_str(), nullptr, 10);
}

// Split a complete response into status code and body (chunked decoded).
// False if it is not a parseable HTTP response.
static inline bool http_parse(const std::string &raw, int &status, std::string &body) {
  if (raw.compare(0, 5, "HTTP/") != 0)
    return false;
  const size_t sp = raw.find(' ');
  const size_t end = raw.find("\r\n\r\n");
  if (sp == std::string::npos || end == std::string::npos || sp > end)
    return false;
  status = atoi(raw.c_str() + sp + 1);
  size_t pos = end + 4;
  if (!http_is_chunked(raw, end)) {
    const std::string cl = http_header(raw, end, "content-length");
    size_t len = raw.size() - pos;
    if (!cl.empty()) {
      const size_t want = strtoul(cl.c_str(), nullptr, 10);
      if (want > len)
        return false;  // cut off
      len = want;
    }
    body = raw.substr(pos, len);
    return true;
  }
  body.clear();
  for (;;) {
    const size_t eol = raw.find("\r\n", pos);
    if (eol == std::string::npos)
      return false;
    const size_t size = strtoul(raw.c_str() + pos, nullptr, 16);
    if (size == 0)
      return true;
    if (eol + 2 + size > raw.size())
      return false;
    body.append(raw, eol + 2, size);
    pos = eol + 2 + size + 2;  // skip the chunk's trailing CRLF
  }
}

// GET /state body: "<image>" or "<image> <revision>" (drawing 12, weather 16), optionally
// followed by a transition code: "<image> <revision> <transition>".
static inline void parse_state(const std::string &body, int &image, int &revision, int &transition) {
  image = 0;
  revision = 0;
  transition = 0;
  const char *p = body.c_str();
  char *end;
  image = (int) strtol(p, &end, 10);
  if (end == p)
    return;
  p = end;
  revision = (int) strtol(p, &end, 10);
  if (end == p)
    return;
  transition = (int) strtol(end, nullptr, 10);
}

// GET /img/<id> body into 256 levels (0..255, row by row): 16 newline-separated
// rows (decimal, MSB = leftmost pixel, lit = 255), optionally followed by a line
// of 512 hex digits, two per pixel: then those are the levels. False unless all
// of it is there; `levels` may be partly written then.
static inline bool parse_image(const std::string &body, uint8_t *levels) {
  const char *p = body.c_str();
  for (int i = 0; i < 16; i++) {
    while (*p == '\n' || *p == '\r' || *p == ' ')
      p++;
    char *end;
    const unsigned long v = strtoul(p, &end, 10);
    if (end == p || v > 0xFFFF)
      return false;
    for (int x = 0; x < 16; x++)
      levels[i * 16 + x] = (v >> (15 - x)) & 1 ? 255 : 0;
    p = end;
  }
  while (isspace((unsigned char) *p))
    p++;
  if (*p == '\0')
    return true;
  for (int i = 0; i < 512; i++, p++) {
    if (!isxdigit((unsigned char) *p))
      return false;
    const uint8_t digit = *p <= '9' ? *p - '0' : (*p | 0x20) - 'a' + 10;
    levels[i / 2] = (uint8_t) (levels[i / 2] << 4 | digit);
  }
  while (isspace((unsigned char) *p))
    p++;
  return *p == '\0';
}

}  // namespace worker_sync
}  // namespace esphome
