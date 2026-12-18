# Объяснение изменения: 80-trace-exit-resilience

Контракт: `openspec/changes/80-trace-exit-resilience`, версия 0.3 (`openspec/changes/80-trace-exit-resilience/.openspec.yaml:4`). Требование: `REQ-80-1` (`openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md:3-14`). Это вход к решению Owner.

## 1. Поведенческая дельта

`Trace` — внутренний RAII-объект трассировки: активный конструктор запоминает текущую глубину, увеличивает её и пишет `beg`, а деструктор восстанавливает глубину и пытается записать `end` (`server/src/support/LogTracer.cpp:12-25,37-38`, `server/src/support/LogTracer.h:12-24`). В базе `8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8` деструктор сначала вызывал `_log->trace(...)`, и только потом делал `_counter--` (`8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:server/src/support/LogTracer.cpp:21-25`). Если канал бросал на записи `end`, декремент не выполнялся, а исключение покидало `noexcept`-деструктор (`server/src/support/LogTracer.h:24`) и приводило к `std::terminate`/SIGABRT (`arch/0006-destructors-must-not-throw.md:19-24`, `openspec/changes/80-trace-exit-resilience/proposal.md:7`, `handoffs/current/80/runtime-output/red/criterion.log:6-14`).

| Грань поведения | До | После | Источник |
|---|---|---|---|
| Отказ канала на `end` | Исключение выходит из деструктора; процесс завершается SIGABRT | Исключения `Poco::Exception`, `std::exception` и `...` перехватываются; деструктор возвращается | `server/src/support/LogTracer.cpp:23,37-45`; `arch/0006-destructors-must-not-throw.md:38-45`; `openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md:9` |
| Глубина вложенности при отказе | `_counter--` не выполняется, если `trace` бросил | `_counter.store(_localCounter)` выполняется до попытки `end` и не зависит от её исхода | `server/src/support/LogTracer.cpp:25,37-38`; `openspec/changes/80-trace-exit-resilience/design.md:8` |
| Диагностика отказа | Виден только аварийный `terminate` | Сначала `poco_error` с контекстом; если диагностика тоже бросает — строка `Trace end logging failed: <метка>` в `stderr` через `std::fprintf` | `server/src/support/LogTracer.cpp:26-36`; `openspec/changes/80-trace-exit-resilience/design.md:4`; `openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md:9` |
| Успешный `end` | Точные строки `beg`/`end` с отступами по глубине | Сохраняются те же строки и отступы | `tests/StorageWorkerResilienceTest.cpp:89-97`; `openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md:9` |
| `Trace(nullptr, ...)` | Конструктор выходит раньше, деструктор не работает | Поведение не изменилось: сообщений нет, глубина не меняется | `server/src/support/LogTracer.h:33-47`; `server/src/support/LogTracer.cpp:14-15,23-24`; `tests/StorageWorkerResilienceTest.cpp:91-97` |
| Внешний контур | Публичный API и хранилище не меняются; HA-гарантии не расширяются | Те же границы: меняется только внутренний деструктор трассировки | `openspec/changes/80-trace-exit-resilience/proposal.md:13`; `openspec/changes/80-trace-exit-resilience/design.md:4`; `handoffs/current/80/runtime-output/docwriter/documentation-review.md:16,20` |

## 2. Карта изменения структуры

Границы не двигались: новый API не вводится (`openspec/changes/80-trace-exit-resilience/design.md:4`), `server/src/support/LogTracer.h` не изменён, а продуктовая дельта состоит только из `server/src/support/LogTracer.cpp` (`handoffs/current/80/runtime-output/reviewer/review.md:25,34`). Изменение применяет уже принятый ADR-0006 (`arch/0006-destructors-must-not-throw.md:3,36-45`) к существующему `Trace::~Trace() noexcept` (`server/src/support/LogTracer.h:24`). Новое устройство диагностики — резервный вывод в `stderr` в обход отказавшего канала (`server/src/support/LogTracer.cpp:34-35`, `handoffs/current/80/runtime-output/security/security.md:19`).

```mermaid
flowchart TD
    A["Trace::~Trace() noexcept"] --> K{"_log != nullptr?"}
    K -->|"нет"| Z["выход без изменений: no-op"]
    K -->|"да"| B["_counter.store(_localCounter)<br/>новое: глубина возвращается до end logging"]
    B --> C["_log->trace(... end ...)<br/>формат без изменений"]
    C -->|"успех"| X["выход без исключения"]
    C -->|"исключение"| D["catch Poco::Exception / std::exception / ...<br/>новое"]
    D --> E["poco_error(*_log, ...)<br/>новая первая диагностика"]
    E -->|"успех"| X
    E -->|"исключение"| F["catch тех же классов<br/>новое"]
    F --> G["std::fprintf(stderr, ...)<br/>новый резерв"]
    G --> X
```

На схеме показан изменённый путь активного `Trace`; ветка `_log == nullptr` остаётся прежним no-op (`server/src/support/LogTracer.cpp:12-15,23-24`).

## 3. Изменённый сценарий во времени

Порядок в деструкторе изменён: восстановление глубины перенесено до попытки записать `end` (`server/src/support/LogTracer.cpp:25,37-38`; для сравнения: `8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:server/src/support/LogTracer.cpp:21-25`). Поэтому после отказа канала следующая трассировка видит глубину, которая была перед соответствующим `Trace`, а не сдвинутую после него (`openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md:9`, `openspec/changes/80-trace-exit-resilience/design.md:8`).

```mermaid
flowchart LR
    subgraph Before["До: порядок в деструкторе"]
        B1["_log->trace(... end ...)"] -->|"успех"| B2["_counter--"]
        B1 -->|"исключение"| B3["std::terminate → SIGABRT<br/>_counter не уменьшен"]
    end
    subgraph After["После: порядок в деструкторе"]
        A1["_counter.store(_localCounter)"] --> A2["_log->trace(... end ...)"]
        A2 -->|"успех"| A3["выход"]
        A2 -->|"исключение"| A4["poco_error"]
        A4 -->|"успех"| A3
        A4 -->|"исключение"| A5["stderr: Trace end logging failed: метка"]
        A5 --> A3
    end
```

Защищённый тест воспроизводит этот порядок: канал бросает на `end trace_exit_probe` и на любом последующем `log` (`tests/StorageWorkerResilienceTest.cpp:56-69,82-85`), затем тест создаёт внешний `trace_after_failure`, выключенный `Trace(nullptr, "trace_disabled")` и вложенный `trace_nested` (`tests/StorageWorkerResilienceTest.cpp:87-93`). Он ожидает точную последовательность `beg trace_after_failure`, `>beg trace_nested`, `>end trace_nested`, `end trace_after_failure` (`tests/StorageWorkerResilienceTest.cpp:94-97`). `ASSERT_EXIT` требует успешного выхода и наличия метки `trace_exit_probe` в `stderr` (`tests/StorageWorkerResilienceTest.cpp:101-110`).

## 4. Связь с намерением: требование → реализация → проверка

| Звено | Содержание | Источник |
|---|---|---|
| Требование | `Trace` удерживает исключения end logging, сохраняет диагностику с меткой при отказе канала, восстанавливает глубину и сохраняет формат обычной/выключенной трассировки | `openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md:3-14` |
| Инвариант | Деструктор не выпускает исключения; сбой логируется и не подавляется молча | `arch/0006-destructors-must-not-throw.md:36-45` |
| Реализация | `_counter.store(_localCounter)`; три семейства `catch` на `end`; `poco_error`; резервный `std::fprintf` в `stderr` | `server/src/support/LogTracer.cpp:23-47` |
| Защищённый тест | Сценарий `StorageWorkerResilienceTest.TraceExitLoggingFailure` | `tests/StorageWorkerResilienceTest.cpp:101-110` |
| Красный сценарий на базе | Смерть по сигналу 6: `uncaught exception of type std::runtime_error: trace sink unavailable` | `handoffs/current/80/runtime-output/red/criterion.log:6-14` |
| Защищённый тест на кандидате | `OK`, `PASSED 1 test.`, `EXIT=0` | `handoffs/current/80/runtime-output/reviewer/test-protected.log:5-12` |
| Полный прогон reviewer | `exit 0`; 195 тестов из 30 наборов, `PASSED 195 tests` | `handoffs/current/80/runtime-output/check-1e1cb1f6eb454d65a18bd0c20d1269b8.json`; в отчёте самого ревьюера локальный прогон без сети — 183/183, `WireContractTest` оставлен доверенному контуру (`handoffs/current/80/runtime-output/reviewer/review.md:16-18`) |
| NFR | ABBA, 9 повторов на сторону; все 15 путей `pass`; максимальная дельта CPU `+4.127%` на `Topic_AutoAck_NonPersistent_RoundTrip`, порог `+5%` | `handoffs/current/80/runtime-output/nfr/report.md:14-20` |
| Conformance | Защищённый тест 1/1, набор `StorageWorkerResilienceTest.*` 4/4; независимый прогон — `exit 0`, 195/195 | `handoffs/current/80/runtime-output/conformance/conformance.md:30-34`; `handoffs/current/80/runtime-output/check-8c27b0efe5094eb0aefbd55fdf9080a5.json` |
| Security | Область применения — N/A; защищённый тест 1/1, набор 4/4; независимый ASan-прогон — `exit 0`, 195/195 | `handoffs/current/80/runtime-output/security/security.md:3-12,21-25`; `handoffs/current/80/runtime-output/check-f90d95aa3d094bae940ee7a9ad65aaba.json` |
| DocWriter | `openspec.py validate` — 0 ошибок; `trace.py sdd/tests` — 0 ошибок; публичные руководство и API не обновляются | `handoffs/current/80/runtime-output/docwriter/documentation-review.md:8-12,16,24-27` |

## 5. Точки решения

- **Граница ADR-0006 уже задана.** Принятый ADR требует перехватывать `Poco::Exception`, `std::exception` и `...`, логировать сбой и не выпускать исключение из деструктора (`arch/0006-destructors-must-not-throw.md:36-45`). Пилот не выбирает альтернативу ADR, а применяет Решение 1–3 к `Trace::~Trace` (`openspec/changes/80-trace-exit-resilience/design.md:4`).
- **Отказ самого диагностического канала.** Если основной канал бросает при любом `log`, диагностика с контекстом должна оставаться наблюдаемой (`openspec/changes/80-trace-exit-resilience/design.md:4`). Уточнение Owner зафиксировано в контракте: сначала `poco_error`, при его отказе — метка трассы в `stderr`, при этом исключения диагностического пути удерживаются (`openspec/changes/80-trace-exit-resilience/design.md:4`; `openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md:9`). Поэтому вызов `poco_error` обёрнут в те же три `catch`, а резервный `std::fprintf` в `stderr` не переиспользует отказавший канал (`server/src/support/LogTracer.cpp:26-36`, `handoffs/current/80/runtime-output/security/security.md:19`).
- **Свобода реализации.** Контракт оставил Producer выбор организации обработчиков без обязательного дублирования, момента восстановления глубины и формы диагностики в пределах критериев (`openspec/changes/80-trace-exit-resilience/design.md:4`). В результате выбраны локальная лямбда `diagnose`, `_counter.store(_localCounter)` до `end` и `std::fprintf` как резерв (`server/src/support/LogTracer.cpp:25-36`).
- **Что остаётся решением Owner.** По контракту приёмка и архив запрещены до PR-решения Owner (`openspec/changes/80-trace-exit-resilience/tasks.md:7`). Этот документ не принимает решение. Для него существенны границы эффекта — локальный отказ end logging без расширения HA (`openspec/changes/80-trace-exit-resilience/proposal.md:13`), результат NFR `+4.127%` при пороге `+5%` (`handoffs/current/80/runtime-output/nfr/report.md:17-20`), `N/A` по security scope (`handoffs/current/80/runtime-output/security/security.md:3-5`) и различие контуров прогона `WireContractTest` (`handoffs/current/80/runtime-output/reviewer/review.md:17`; `handoffs/current/80/runtime-output/check-1e1cb1f6eb454d65a18bd0c20d1269b8.json`).

## 6. Цена отката

- Откат по контракту означает отмену продуктовой дельты в выделенной ветке без изменения принятого ADR и `main` (`openspec/changes/80-trace-exit-resilience/design.md:10-11`).
- Продуктовая дельта — один внутренний файл `server/src/support/LogTracer.cpp` (`handoffs/current/80/runtime-output/reviewer/review.md:34`). Публичный API и форматы хранения не менялись (`openspec/changes/80-trace-exit-resilience/specs/broker-diagnostics/spec.md:9`; `handoffs/current/80/runtime-output/docwriter/documentation-review.md:16,20`), поэтому в контракте нет отдельного шага миграции данных.
- Возврат `LogTracer.cpp` к базе возвращает прежний сценарий: отказ end logging снова может выйти из `noexcept`-деструктора и завершить процесс, а глубина останется сдвинутой (`8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:server/src/support/LogTracer.cpp:21-25`; `handoffs/current/80/runtime-output/red/criterion.log:6-14`).
- Принятый ADR-0006 и `main` остаются вне отката (`openspec/changes/80-trace-exit-resilience/design.md:10-11`); пакеты и журналы проверок остаются в `handoffs/current/80/runtime-output/` как сохранённые свидетельства (`openspec/changes/80-trace-exit-resilience/tasks.md:31`).

## 7. Демонстрация «до и после»

Сценарий наблюдаем без сетевого брокера: тест работает с локальными `Poco::Logger` и тестовым каналом (`tests/StorageWorkerResilienceTest.cpp:56-98`). Команды ниже человек выполняет сам в отдельной временной копии; конфигурация и сборка следуют `PROJECT.md:112-119`, запуск — это тот же защищённый тест `StorageWorkerResilienceTest.TraceExitLoggingFailure` (`tests/StorageWorkerResilienceTest.cpp:102`).

**После (кандидат).**

```bash
VCPKG_ROOT=/path/to/vcpkg cmake --preset debug -DENABLE_TESTS=ON
cmake --build --preset debug --parallel
./cmake-build-debug/tiny_mq --gtest_filter='StorageWorkerResilienceTest.TraceExitLoggingFailure'
```

Ожидаемая картина: `[       OK ] StorageWorkerResilienceTest.TraceExitLoggingFailure` и `[  PASSED  ] 1 test.` с кодом 0. Такие же строки и `EXIT=0` зафиксированы в `handoffs/current/80/runtime-output/reviewer/test-protected.log:5-12`.

**До (база).** В той же временной копии вернуть только продуктовый файл к базовой ревизии и пересобрать:

```bash
git show 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:server/src/support/LogTracer.cpp > server/src/support/LogTracer.cpp
cmake --build --preset debug --parallel
./cmake-build-debug/tiny_mq --gtest_filter='StorageWorkerResilienceTest.TraceExitLoggingFailure'
```

Ожидаемая картина: смерть по сигналу 6 с `libc++abi: terminating due to uncaught exception of type std::runtime_error: trace sink unavailable`; тот же результат зафиксирован в `handoffs/current/80/runtime-output/red/criterion.log:6-14`.
