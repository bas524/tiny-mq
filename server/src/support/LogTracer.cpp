//
// Created by Alexander Bychuk on 29.01.2022.
//

#include "LogTracer.h"
#include <Poco/String.h>
#include <cstdio>
#include <exception>
namespace tiny_mq {
namespace log {
thread_local std::atomic_int64_t Trace::_counter = {0};
Trace::Trace(Poco::Logger *l, const std::string &func)
    : _log(l) {
  // Early-exit avoids any allocation when tracing is disabled.
  if (!_log) return;
  _func = func;
  _localCounter = _counter.load();
  _beg = std::string(_localCounter, '>');
  _end = _beg;
  _counter++;
  _log->trace("%sbeg %s", _beg.value(), _func.value());
}
Trace::~Trace() noexcept {
  if (_log) {
    _counter.store(_localCounter);
    const auto diagnose = [this]() noexcept {
      try {
        poco_error(*_log, "Trace end logging failed: " + _func.value());
        return;
      } catch (const Poco::Exception&) {
      } catch (const std::exception&) {
      } catch (...) {
      }
      // Avoid allocating or reusing the failed logging channel in the fallback.
      std::fprintf(stderr, "Trace end logging failed: %s\n", _func.value().c_str());
    };
    try {
      _log->trace("%send %s", _end.value(), _func.value());
    } catch (const Poco::Exception&) {
      diagnose();
    } catch (const std::exception&) {
      diagnose();
    } catch (...) {
      diagnose();
    }
  }
}
}  // namespace log
}  // namespace tiny_mq
