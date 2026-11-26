/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *                                                                         *
 *   This program is free software: you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation, either version 3 of the License, or     *
 *   (at your option) any later version.                                   *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_COMMON_H
#define Q4WINE_BACKEND_COMMON_H

#include <QString>
#include <atomic>
#include <functional>

namespace q4w {

//! Progress callback: done/total units (bytes, entries...). total < 0 = unknown.
using ProgressFn = std::function<void(qint64 done, qint64 total)>;
//! Log callback: one human-readable line (no trailing newline).
using LogFn = std::function<void(const QString &line)>;
//! Cooperative cancellation flag, may be null.
using CancelFlag = const std::atomic_bool *;

//! Callbacks bundle passed to long-running operations.
struct Task {
  ProgressFn progress;
  LogFn log;
  CancelFlag cancel = nullptr;

  bool cancelled() const { return cancel && cancel->load(); }
  void say(const QString &line) const {
    if (log) log(line);
  }
  void step(qint64 done, qint64 total) const {
    if (progress) progress(done, total);
  }
};

//! Simple result type: ok or an error message.
struct Result {
  bool ok = true;
  QString error;

  static Result success() { return {}; }
  static Result failure(const QString &message) { return {false, message}; }
  explicit operator bool() const { return ok; }
};

}  // namespace q4w

#endif  // Q4WINE_BACKEND_COMMON_H
