# Объяснение изменения — 82 Локальный снимок оператора

> **Это вход человеческого решения** (AEF, Стандарт 4), а не его подтверждение. Здесь нет вердикта
> о корректности: её подтверждают шлюзы, отчёты которых перечислены ниже по ссылкам.
> Каждое утверждение несёт источник. Утверждение без источника — дефект этого документа.
>
> Класс документа: **K4 — историческое знание** после приёмки (до приёмки — рабочий вход решения).
> Разделы 2, 3 и 7 — по применимости; неприменимый раздел удаляется с одной строкой почему.

- **Спецификация:** `docs/jms-spec/73-jakarta-broker-transport.md#REQ-73-6`; уточнение —
  `openspec/changes/82-operator-local-snapshot-m28/specs/broker-diagnostics/spec.md`
- **Адресат решения:** `Owner` (Александр Бычук) / назначенный инженер-рецензент
- **Дельта:** `openspec/changes/82-operator-local-snapshot-m28/specs/broker-diagnostics/spec.md`
- **Отчёты шлюзов:** `rt/check-3acea12309184dafb71d375005db50f6.json`,
  `rt/check-5aab119b7afe4e07b130384e6f3d15c2.json` (reviewer);
  `rt/check-748450789f6842e0a0c46cf8ab067aaf.json` (conformance);
  `rt/check-7bb77021aea446d2839b6e2711d680e7.json` (security);
  `rt/mini-pc-2/stdout.json`, `rt/nfr/result.json` (nfr);
  отчёт стадии знания — `rt/docwriter/documentation-review.md`
- **Составлено:** `claude-deepseek-flash`, 2026-12-20 — стадия объяснения, независима от агента-автора
- **Субъект квитанций:** `ce2519e852b128d83ea8843650b0b70c0fb58e5f5cf52c2f746c1b0632e08aa4` —
  совпадает с привязкой reviewer, conformance, security и nfr (`rt/reviewer/result.json:17-19`;
  `rt/conformance/result.json:16-18`; `rt/security/result.json:16-18`; `rt/nfr/result.json:28-30`)

## Сокращения путей

| Сокращение | Полный путь |
|---|---|
| `spec.md` | `openspec/changes/82-operator-local-snapshot-m28/specs/broker-diagnostics/spec.md` |
| `design.md` | `openspec/changes/82-operator-local-snapshot-m28/design.md` |
| `proposal.md` | `openspec/changes/82-operator-local-snapshot-m28/proposal.md` |
| `tasks.md` | `openspec/changes/82-operator-local-snapshot-m28/tasks.md` |
| `tests` | `tests/OperatorSnapshotTest.cpp` |
| `BrokerServer.h` | `server/src/transport/BrokerServer.h` |
| `BrokerServer.cpp` | `server/src/transport/BrokerServer.cpp` |
| `Exchange.h` | `server/src/routing/Exchange.h` |
| `Exchange.cpp` | `server/src/routing/Exchange.cpp` |
| `Destination.h` | `server/src/routing/Destination.h` |
| `Destination.cpp` | `server/src/routing/Destination.cpp` |
| `Session.cpp` | `server/src/session/Session.cpp` |
| `rt/` | `handoffs/current/82/runtime-output/` |
| `review-model.md` | `rt/reviewer/review.md` |
| `review-check-1.json` | `rt/check-3acea12309184dafb71d375005db50f6.json` |
| `review-check-2.json` | `rt/check-5aab119b7afe4e07b130384e6f3d15c2.json` |
| `conformance-check.json` | `rt/check-748450789f6842e0a0c46cf8ab067aaf.json` |
| `security-check.json` | `rt/check-7bb77021aea446d2839b6e2711d680e7.json` |
| `nfr.json` | `rt/nfr/result.json` |
| `producer.json` | `rt/producer/result.json` |
| `producer.diff` | `rt/producer/artifact.diff` |

## 1. Что изменится в поведении

| Что увидят иначе | Было | Стало | Источник |
|---|---|---|---|
| Локальный C++ код читает health listener | Публичной read-only статистики нет (`design.md:7`) | `BrokerServer::operatorSnapshot(queueName).health` возвращает `BrokerHealth`: `not_started`, `running`, `stopping` или `stopped` (`spec.md:11-14`; `design.md:18-20`; `BrokerServer.h:18-22,73`). Это lifecycle listener этого экземпляра, а не здоровье core/storage workers (`proposal.md:30`; `design.md:20`) | `OperatorSnapshotTest.Lifecycle` (`tests:112-179`) |
| Локальный C++ код читает ready backlog обычной permanent queue | Публичного read-only входа нет (`design.md:7`) | `readyBacklog` — `std::optional<std::uint64_t>` для точного непустого имени постоянной queue без URI-декодирования. Отсутствующая очередь, topic-only или temporary-only дают `nullopt`; существующая пустая — `0`; очередь не создаётся (`spec.md:16-19,26-29`; `design.md:18,22,40`; `proposal.md:32-33`; `Exchange.cpp:271-283`) | `OperatorSnapshotTest.ReadyBacklog`, `MissingAndArguments` (`tests:182-250,338-368`) |
| Что именно считает backlog | Метрики нет (`design.md:7`) | Сумма десяти priority bands очереди под `DestinationMutex` в момент захвата mutex (при покое точное, при конкуренции может устареть сразу после возврата): учитываются физически присутствующие записи, включая уже истёкшие и уже вставленные prepared с неопубликованным `_publication`; исключены claimed/inflight, staged, ещё не вставленные prepared, delay/retry (`spec.md:21-24,36-39`; `design.md:22,34,44`; `Destination.cpp:16-23`; `Session.cpp:399-424`). Это occupancy ready-set, а не число немедленно подходящих сообщений | `OperatorSnapshotTest.ReadyBacklog`, `TransactionAndDelay`, `OccupancyAndPrivacy` (`tests:182-250,253-335,457-514`) |
| Наблюдение не меняет доставку | API нет (`design.md:7`) | Снимок не создаёт очередь, consumer или claim, не извлекает и не квитирует сообщения, не меняет delivery attempts и не раскрывает headers, body или identity (`spec.md:9,18,38`; `proposal.md:14,30`; `design.md:22,24`) | `OperatorSnapshotTest.ReadyBacklog`, `OccupancyAndPrivacy` (`tests:182-250,457-514`) |
| Ошибки входа | API нет (`design.md:7`) | Пустое имя даёт `Poco::InvalidArgumentException`, в том числе при отсутствующем `Exchange`; непустое имя при `dependencies.exchange == nullptr` даёт `Poco::IllegalStateException`; отсутствующая очередь даёт `nullopt` без создания (`spec.md:26-29`; `design.md:18,38,47`; `BrokerServer.cpp:464-469`) | `OperatorSnapshotTest.MissingAndArguments` (`tests:338-368`) |
| Конкурентное чтение и остановка | API нет (`design.md:7`) | Чтение разрешено параллельно send/receive/commit/recover, `stop()` и завершению worker, но запрещено параллельно `startLoopback()`; `health` и `readyBacklog` читаются отдельно, общий атомарный снимок пары не обещается (`spec.md:31-34,51-53`; `design.md:18-20`) | `OperatorSnapshotTest.ConcurrentSnapshot`, `Lifecycle` (`tests:371-454,112-179`) |
| Край запуска и остановки | Публичной health нет (`design.md:7`) | Исключение до создания worker оставляет `health` в `not_started`; внутренний выход worker переводит его в `stopped`; `stop()` до старта даёт `stopped`; повторный `startLoopback()` после stop по-прежнему бросает `Poco::IllegalStateException` (`design.md:18,20,38,47`; `BrokerServer.cpp:436-461`; `spec.md:45-49`) | `OperatorSnapshotTest.Lifecycle` (`tests:112-179`); структурный review `WorkerCreationFailure` (`review-model.md:22`) |

**Что НЕ изменилось, хотя можно было ожидать:** wire-протокол и STOMP-путь, формат persistence,
commit/recovery, обычная выдача сообщений, remote admin/manage ACL, TLS, SDK и новые зависимости не
меняются; полный REQ-73-6 не закрывается (`proposal.md:10,18,26`; `design.md:26,30`; `spec.md:9`).
Изменён только локальный read-only C++ вход и его внутренние read-only методы; изменённые файлы —
шесть server source-файлов (`review-model.md:30`; `producer.diff`).
Отдельный deleted-сценарий обычной permanent queue не вводится: удаление назначения доступно
temporary (`design.md:24`).

## 2. Что изменилось в устройстве

На схеме `NEW` — новые сущности, `CHG` — изменённая видимость/поток; остальные узлы существовали до
изменения.

```mermaid
flowchart LR
  subgraph before["Было"]
    B1["BrokerServer::Impl<br/>started, stopping"]
    B2["Exchange<br/>реестр под _mutex"]
    B3["Destination: DeliveryState<br/>10 priority bands под DestinationMutex"]
    B1 -. "публичного read-only входа нет" .-> B2
    B2 --> B3
  end

  subgraph after["Стало"]
    A1["NEW: BrokerServer::operatorSnapshot"]:::new
    A2["NEW: BrokerHealth / OperatorQueueSnapshot"]:::new
    A3["NEW: BrokerServer::Impl::health<br/>atomic"]:::new
    A4["NEW: Exchange::operatorReadyBacklog<br/>private, registry lock -> shared_ptr"]:::new
    A5["NEW: Destination::operatorReadyBacklog<br/>private"]:::new
    A6["CHG: DeliveryState::operatorReadyBacklog<br/>private, mutable _mutex"]:::changed
    A1 --> A2
    A1 --> A3
    A1 --> A4
    A4 --> A5
    A5 --> A6
  end

  classDef new fill:#e8f5e9,stroke:#2e7d32,color:#1b5e20
  classDef changed fill:#fff3e0,stroke:#ef6c00,color:#e65100
```

- **Появилось:** `BrokerHealth`, `OperatorQueueSnapshot` и публичный `BrokerServer::operatorSnapshot` —
  `BrokerServer.h:18-22,73`; `BrokerServer.cpp:464-469`.
- **Появилось:** приватное атомарное состояние `BrokerServer::Impl::health`: инициализация, завершение
  worker, публикация `running` после создания worker и переходы `stop()` — `BrokerServer.cpp:113,409,449-450,454-461`.
- **Появилось:** приватные `Exchange::operatorReadyBacklog`, `Destination::operatorReadyBacklog` и
  `DeliveryState::operatorReadyBacklog` — `Exchange.h:19`; `Exchange.cpp:271-283`; `Destination.h:175`;
  `Destination.cpp:16-27`.
- **Изменило видимость, но не границу зависимости:** `BrokerServer` получает доступ к `Exchange`
  (`friend class BrokerServer`), а `_mutex` в `Exchange` и `DeliveryState` стал `mutable` для
  const-чтения — `Exchange.h:59,64`; `Destination.h:145`. Направление остаётся `server -> core`, без
  обратного include/link (`BrokerServer.cpp:3`; `arch/0004-build-targets-layout.md:16-25`; `design.md:26,42`).
- **Сохранён порядок синхронизации:** registry lock отпускается до захвата delivery lock; сумма
  десяти `deque::size` выполняется под `DestinationMutex`; новых счётчиков на send/receive и обхода
  сообщений нет (`Exchange.cpp:271-282`; `Destination.cpp:16-23`; `design.md:24`; `review-model.md:21`).
- **Удалено:** нет. Дифф состоит из добавлений и двух замен `_mutex` на `mutable _mutex`
  (`producer.diff`; `review-model.md:30`).

## 3. Изменённый сценарий

### Lifecycle listener

```mermaid
stateDiagram-v2
  [*] --> not_started
  not_started --> running: startLoopback(), worker создан
  not_started --> not_started: исключение до создания worker
  not_started --> stopping: stop() до старта
  running --> stopping: stop()
  stopping --> stopped: worker завершён или отсутствует
  running --> stopped: worker завершился по внутренней ошибке
  stopped --> stopped: повторный stop()
  note right of stopped: startLoopback() после stop() бросает исключение и не меняет health
```

`health` — атомарное состояние экземпляра: `running` публикуется через CAS из `not_started` только
после успешного создания worker и не перезаписывает уже наступивший `stopped`
(`BrokerServer.cpp:113,446-450`; `review-model.md:22`). Внутренний выход worker сохраняет `stopped`
из `run()` (`BrokerServer.cpp:405-409`), а `stop()` переводит состояние через `stopping` и после
завершения worker — в `stopped` (`BrokerServer.cpp:454-461`). Это только lifecycle listener; здоровья
core/storage workers метрика не доказывает (`design.md:20`; `proposal.md:30`).

### Путь чтения снимка

```mermaid
sequenceDiagram
  participant C as Локальный C++ код
  participant B as BrokerServer
  participant E as Exchange
  participant D as Destination / DeliveryState
  C->>B: operatorSnapshot(queueName)
  B->>B: queueName.empty() ? InvalidArgumentException
  B->>B: exchange == nullptr ? IllegalStateException
  B->>B: health.load()
  B->>E: operatorReadyBacklog(queueName)
  E->>E: lock _mutex, найти hash, скопировать shared_ptr, unlock
  alt очередь не найдена, topic-only или temporary-only
    E-->>B: nullopt
  else обычная permanent queue
    E->>D: operatorReadyBacklog()
    D->>D: lock DestinationMutex, сумма 10 deque::size, unlock
    D-->>E: count
    E-->>B: optional(count)
  end
  B-->>C: {health, readyBacklog}
```

В одном вызове `health` загружается до обращения к `Exchange`, а `readyBacklog` вычисляется после;
общей атомарной пары нет (`BrokerServer.cpp:464-469`; `design.md:20`). Пустое имя проверяется раньше
отсутствия `Exchange` (`BrokerServer.cpp:465-466`; `design.md:47`). Реестр удерживается только для
поиска и копирования `shared_ptr`, затем отпускается до захвата mutex очереди
(`Exchange.cpp:271-282`; `design.md:24`). Поиск не создаёт очередь и не вызывает claim
(`design.md:24`).

## 4. Связь с намерением

| Требование спецификации | Чем закрыто | Чем подтверждено |
|---|---|---|
| `REQ-82-1 / Lifecycle` | `BrokerServer::Impl::health` и `operatorSnapshot` (`BrokerServer.cpp:113,409,436-469`; `BrokerServer.h:18-22,73`) | `OperatorSnapshotTest.Lifecycle` (`tests:112-179`); две квитанции reviewer `review-check-1.json`, `review-check-2.json` — exit 0, 200/200. В модельной песочнице Lifecycle блокировался loopback (`review-model.md:9,34`); исполнение с loopback и TSan отнесено к доверенному контуру (`tasks.md:54`; `rt/reviewer/result.json:7-8`) |
| `REQ-82-1 / ReadyBacklog` | Сумма десяти bands и exact lookup постоянной queue (`Destination.cpp:16-27`; `Exchange.cpp:271-283`) | `OperatorSnapshotTest.ReadyBacklog` (`tests:182-250`); reviewer `review-check-1.json`, `review-check-2.json`, conformance `conformance-check.json`, security `security-check.json` — exit 0, 200/200 |
| `REQ-82-1 / TransactionAndDelay` | Физические bands без счётчиков и TTL-cleanup; подготовка и публикация не менялись (`Destination.cpp:16-23`; `Session.cpp:399-424`) | `OperatorSnapshotTest.TransactionAndDelay` (`tests:253-335`); структурный review `PreparedOccupancy` (`review-model.md:20`); квитанции reviewer/conformance/security |
| `REQ-82-1 / MissingAndArguments` | Приоритет пустого имени, `IllegalStateException` без `Exchange`, exact lookup без создания (`BrokerServer.cpp:464-469`; `Exchange.cpp:271-280`) | `OperatorSnapshotTest.MissingAndArguments` (`tests:338-368`); квитанции reviewer/conformance/security |
| `REQ-82-1 / ConcurrentSnapshot` | `DestinationMutex` вокруг суммы bands, атомарное `health`, отсутствие claim в пути снимка (`Destination.cpp:16-23`; `BrokerServer.cpp:113,464-469`) | `OperatorSnapshotTest.ConcurrentSnapshot` (`tests:371-454`); квитанции reviewer/conformance/security; TSan-исполнение закреплено за доверенным контуром (`tasks.md:54`; `rt/reviewer/result.json:8`) |
| `REQ-82-1 / OccupancyAndPrivacy` | В `OperatorQueueSnapshot` только health и optional count; чтение не обращается к полям сообщения (`BrokerServer.h:18-22`; `Destination.cpp:16-23`) | `OperatorSnapshotTest.OccupancyAndPrivacy` (`tests:457-514`); квитанции reviewer/conformance/security |
| Независимые структурные критерии | `PreparedOccupancy`, `SnapshotCostAndLocks`, `WorkerCreationFailure` | `review-model.md:20-22`; `spec.md:45-49` |
| Наследуемый cpp-nfr | Горячий путь и transport затронуты; методика — paired ABBA, 15 hot/delivery путей и 2 wire-профиля | `nfr.json:4,11,16-21`; `rt/nfr/recalc.log:28-32`: 17 путей, max CPU +1.726960%, max CV 4.3856%, `wire_operations=true`, расхождений с retained нет |

Переданные квитанции фиксируют: reviewer — две квитанции с exit 0 и 200/200; conformance — exit 0,
200/200; security — ASan, exit 0, 200/200; nfr — 17 путей, максимум +1.726960% CPU time/op и
максимальный CV 4.3856% при бюджете +5% и CV ≤5% (`review-check-1.json`, `review-check-2.json`,
`conformance-check.json`, `security-check.json`, `nfr.json:4,16-21`). Здесь это перечисление
наблюдений шлюзов, а не собственный вердикт объяснения.
В сценариях `ReadyBacklog`, `TransactionAndDelay`, `ConcurrentSnapshot` и `OccupancyAndPrivacy`
отдельно проходят persistent и non-persistent сообщения (`tests:184,255,373,459`).

## 5. Точки решения

| Развилка | Что выбрано | Кто решил | Источник |
|---|---|---|---|
| Какой срез REQ-73-6 делать первым | Локальный C++ read-only снимок health и ready-set occupancy; remote admin, manage ACL, TLS и SDK не входят; полный REQ-73-6 остаётся открытым | `Owner` (business approved) | `proposal.md:10,14,18`; `tasks.md:45-47`; `spec.md:9` |
| Что считать readyBacklog | Физическая occupancy десяти ready bands под mutex: expired и уже вставленные prepared учитываются; claimed, staged, ещё не вставленные prepared, delay/retry исключаются; TTL cleanup и eligibility oracle не добавляются | Спецификация-факт и design v0.7 | `spec.md:21-24,36-39`; `design.md:22,34,44`; `tasks.md:52` |
| Как вести себя при остановке и гонке с worker | Разрешено читать снимок параллельно `stop()` и завершению worker (вариант A); одновременный `startLoopback()` запрещён; ошибка создания worker оставляет `not_started`; новая гарантия повторного start не вводится | `Owner` (вариант A) и design | `design.md:18,20,38,47`; `spec.md:51-53`; `review-model.md:22` |
| Как удержать стоимость снимка | Суммировать существующие размеры десяти bands под `DestinationMutex`; не добавлять счётчики на send/receive, не обходить сообщения и не удерживать registry + delivery locks одновременно | Архитектурное решение и независимый structural review | `design.md:24`; `spec.md:47`; `review-model.md:21` |
| Приоритет ошибок аргументов | Пустое имя проверяется до проверки наличия `Exchange` и даёт `Poco::InvalidArgumentException` даже в совместном неверном входе | Закреплённое условие пакета (`policy.scope_decision`) | `proposal.md:35-36`; `design.md:47`; `tasks.md:60`; `tests:364-366` |

В `producer.json` и `rt/reviewer/result.json` поле `questions` пусто; остановка Producer в
`producer.json` имеет `wait_reason: environment`, а не вопрос по постановке (`producer.json:2-4`;
`rt/reviewer/result.json:2-4`).
Ограничение loopback в модельной среде и вынесение Lifecycle/TSan в доверенный контур
зафиксированы отдельно (`review-model.md:34-35`; `tasks.md:54`).

## 6. Цена отката

- **Откатывается:** новые read-only методы и их вызовы удаляются одним срезом; сохранённые сообщения,
  форматы хранения, wire и доставка не затрагиваются (`design.md:28-30`; `proposal.md:18`).
- **Уже необратимо:** нет. Новый формат данных, сетевая команда, миграция или внешний эффект не
  вводятся (`design.md:26,30`; `spec.md:9`; `review-model.md:30`).
- **Класс обратимости** (Стандарт 21): обратимое — изменение ограничено локальным read-only API,
  его вызовами и приватным атомарным состоянием; данные и протокол сохраняются (`design.md:28-30`).

## 7. Демонстрация

Раздел опущен: в проекте не поднят эфемерный экземпляр продукта для штатного сценария «до и после»
— `DEMO_CMD` равен `— (сетевого брокера нет)` (`PROJECT.md:81`). Локальный C++ API наблюдаем только
из встраивающего приложения или защищённых тестов `tests/OperatorSnapshotTest.cpp`, а не отдельным
запуском эфемерного брокера (`proposal.md:14`; `tests:1`).
