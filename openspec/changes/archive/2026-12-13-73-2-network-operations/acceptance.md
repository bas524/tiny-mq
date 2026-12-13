# Объяснение изменения — 73-2 Сетевые операции и итог команды

Owner принял REQ-73-2 и первый сетевой baseline 12.12.2026, затем подтвердил
архивирование 13.12.2026. Исходный пакет и сырые свидетельства сохраняются
в локальном аудите Native Runtime.

> **Это вход человеческого решения** (AEF, Стандарт 4), а не его подтверждение. Здесь нет
> вердикта о корректности: её подтверждают шлюзы, отчёты которых перечислены ниже по ссылкам.
> Каждое утверждение несёт источник. Утверждение без источника — дефект этого документа.
>
> Класс документа: **K4 — историческое знание** после приёмки (до приёмки — рабочий вход решения).
> Разделы 2, 3 и 7 — по применимости; неприменимый раздел удаляется с одной строкой почему.

- **Спецификация:** `docs/jms-spec/73-jakarta-broker-transport.md`
- **Адресат решения:** `Owner` Alexander B
- **Дельта:** `openspec/changes/73-2-network-operations/specs/jakarta-broker-transport/spec.md`
- **Отчёты шлюзов:** `handoffs/current/73/runtime-output/check-a9979f3ab11449438ccb81adb54aab69.json` (reviewer),
  `check-db91bc1b3d2f415bb7985e6232b6f1bf.json` (nfr), `check-c9ad2acb52c946d6a53dc389400133d0.json` (conformance),
  `check-0974c285bb714ed4b5b706ca6f257e02.json` (security); отчёты DocWriter — в
  `handoffs/current/73/runtime-output/docwriter/`
- **Составлено:** `deepseek-flash`, 2026-12-12 — стадия объяснения, независима от агента-автора;
  исходники агента-автора не использованы

## Сокращения путей

| Сокращение | Полный путь |
|---|---|
| `spec.md` | `openspec/changes/73-2-network-operations/specs/jakarta-broker-transport/spec.md` |
| `design.md` | `openspec/changes/73-2-network-operations/design.md` |
| `proposal.md` | `openspec/changes/73-2-network-operations/proposal.md` |
| `tasks.md` | `openspec/changes/73-2-network-operations/tasks.md` |
| `ADR-0001` | `arch/0001-wire-protocol-protobuf.md` |
| `ADR-0010` | `arch/0010-atomic-local-delivery.md` |
| `ADR-0011` | `arch/0011-stomp-operations-profile.md` |
| `owner-v05.json` | `handoffs/current/73-2/owner-v05.json` |
| `client-guide.md` | `handoffs/current/73/runtime-output/docwriter/client-guide.md` |
| `doc-review.md` | `handoffs/current/73/runtime-output/docwriter/documentation-review.md` |
| `doc-check.log` | `handoffs/current/73/runtime-output/docwriter/documentation-check.log` |
| `docwriter.json` | `handoffs/current/73/runtime-output/docwriter/docwriter.json` |
| `nfr.md` | `handoffs/current/73/runtime-output/nfr/nfr.md` |
| `conformance.md` | `handoffs/current/73/runtime-output/conformance/conformance.md` |
| `security.md` | `handoffs/current/73/runtime-output/security/security.md` |
| `security.json` | `handoffs/current/73/runtime-output/security/security.json` |
| `m14-review.md` | `handoffs/current/73/runtime-output/reviewer/m14-review.md` |
| `m16-review.md` | `handoffs/current/73/runtime-output/reviewer/m16-review.md` |
| `red.log` | `handoffs/current/73/logs/red/wire-red.log` |
| `red-result.json` | `handoffs/current/73/logs/red/gtest-result.json` |
| `m14-tests.log` | `handoffs/current/73/logs/m14-functional-tests.log` |
| `m14-functional.json` | `handoffs/current/73/logs/m14-functional.json` |
| `nfr-result.json` | `handoffs/current/73/logs/nfr-mini-pc/result.json` |
| `wire-verification.json` | `handoffs/current/73/logs/nfr-mini-pc/20261212T165639Z-da9diaji/wire/verification.json` |
| `check-reviewer-final.json` | `handoffs/current/73/runtime-output/check-a9979f3ab11449438ccb81adb54aab69.json` |
| `check-nfr-final.json` | `handoffs/current/73/runtime-output/check-db91bc1b3d2f415bb7985e6232b6f1bf.json` |
| `check-conformance-final.json` | `handoffs/current/73/runtime-output/check-c9ad2acb52c946d6a53dc389400133d0.json` |
| `check-security-final.json` | `handoffs/current/73/runtime-output/check-0974c285bb714ed4b5b706ca6f257e02.json` |

Все имена `check-*.json` ниже, включая исторические, означают файлы в каталоге
`handoffs/current/73/runtime-output/`.

Финальный результат M-14/NFR — `nfr-result.json` (run `20261212T165639Z-da9diaji`,
main `42a48e3474420ce03bc5b0c8f1067f578b28de1a`, subject
`17a33e9a97df7d5a9a6cf4bb26721d012db63f2944d590130c05e0fba613372b`); он использован
в разделах 4-5.

## 1. Что изменится в поведении

До изменения сетевой клиент мог установить сеанс STOMP 1.2 по loopback и завершить его;
отправка, получение и транзакции выполнялись через локальный C++ API (`proposal.md:10-14`).
Теперь клиент, согласовавший профиль `operations-v1`, выполняет эти действия через
документированный сетевой контракт (`spec.md:3-29`).

| Что увидят иначе | Было | Стало | Источник |
|---|---|---|---|
| Сетевые прикладные операции | Сеанс STOMP 1.2 по loopback; SEND, RECEIVE и транзакции — только через локальный C++ API. | Клиент открывает сессии и назначения, подписывается, отправляет, получает, подтверждает и выполняет локальные транзакции командами профиля. | `Requirement: Сетевые команды и итог операции` (`spec.md:3-29`); `proposal.md:10-24`; тест `WireContractTest.NetworkOperationMatrix` (`spec.md:105`) |
| Согласование профиля | По REQ-73-1 доступен `framing-v1`; SEND и SUBSCRIBE дают `ERROR unsupported-command`. | `operations-v1` включается только при предложении `framing-v1,operations-v1` и выполнении required; CONNECTED объявляет оба токена. Без согласованного профиля поведение прежнее. | `spec.md:14-19`; тест `WireContractTest.OperationsCapability` (`spec.md:39`); `StompConnection.cpp:792-837` |
| Корреляция результата | Квитанция подтверждала обработку кадра и не отделяла её от прикладного исхода операции. | `RECEIPT` подтверждает обработку служебного кадра; терминальный `MESSAGE` несёт `x-tinymq-command-id`, `x-tinymq-result` и, где нужно, `x-tinymq-session`. | `spec.md:8-12,24-27`; `StompConnection.cpp:483-496,730-738`; тест `WireContractTest.SessionAndReceiptIsolation` (`spec.md:32`) |
| Две логические сессии на одном TCP | Сетевой сеанс был один; прикладные операции шли через локальный API. | Один TCP адресует несколько сессий через handle; ответ связан с командой и сессией; чужой handle отклоняется; задержанный commit на одном TCP не останавливает обмен на другом TCP. | `spec.md:32-37`; `design.md:12-24`; `StompConnection.cpp:508-520,704-738` |
| Подтверждения доставки | Режимы ACK выбирались в локальном C++ API. | Сетевые режимы `client`, `individual`, `auto`, `dups-ok`, `transacted` с матрицей разрешённых ACK, RECOVER, COMMIT и ROLLBACK. | `spec.md:69`; `StompConnection.cpp:600-620`; тест `WireContractTest.NetworkAcknowledgeModes` (`spec.md:69`) |
| Просмотр очереди | Локальный browse. | `BROWSE_OPEN` строит ограниченный снимок (до 16 записей и 65 536 байт полных тел), `BROWSE_NEXT` двигает курсор без claim. | `spec.md:75`; `StompConnection.cpp:653-657,686-689`; тест `WireContractTest.BoundedBrowseAndStop` (`spec.md:75`) |
| Допуск и пределы | Сетевого допуска прикладных операций не было. | Один TCP — одна команда в работе; четыре worker без очереди; вторая корректная команда получает `busy`; при нехватке места под пару отказа TCP закрывается; действуют пределы 65 536 байт тела, 2048 байт метаданных, 32 сессии, 128 живых handle, 64 живых токена и 4 МиБ удерживаемых данных. | `spec.md:25-27`; `design.md:150-172,460-470,510-534`; `StompConnection.cpp:704-728`; тесты `CommandAdmissionAndBudget` и `OperationsResourceLimits` (`spec.md:57,81`) |
| Потеря ответа | Локальный вызов возвращал результат напрямую. | После передачи команды без коррелированного результата клиент видит `unknown`; commit до и после устойчивой записи различается только по хранилищу; безопасный повтор не обещан. | `spec.md:10-12,45-62`; `design.md:40-43`; тесты `CommitReplyLost` и `SendAndAckReplyLost` (`spec.md:45,51`) |
| Документация клиента | `docs/client-guide.md` описывает REQ-73-1. | Подготовлена замена с разделом «Сетевые операции operations-v1»; в рабочем дереве она ещё не применена. | `client-guide.md:127`; `doc-review.md:3,5`; `docwriter.json` |

**Что НЕ изменилось, хотя можно было ожидать:**

- Обычный STOMP-сеанс сохраняет поведение REQ-73-1; без согласованного `operations-v1` SEND и SUBSCRIBE по-прежнему дают `ERROR unsupported-command` с закрытием (`spec.md:18-19`; `proposal.md:28-30`; `client-guide.md:120-124`).
- Локальный C++ API и формат хранения остаются совместимыми; откат не требует миграции записей (`proposal.md:31-34`; `design.md:796-797`).
- Слушатель остаётся на loopback; TLS, аутентификация, серверные XA и автоматический повтор неизвестной команды в этот срез не входят (`proposal.md:29-37`; `client-guide.md:120-124`).
- План protobuf из ADR-0001 сохраняется; `operations-v1` не заменяет будущий кодек, а использует существующую границу `WireConnection` (`ADR-0011:26-30`).
- Существующие 15 горячих путей по-прежнему сравниваются с актуальной main; финальный NFR-отчёт фиксирует максимум `+2.194%` CPU/op при бюджете `+5%` (`nfr.md:17-34`).

**Документация (вход DocWriter).** `client-guide.md` — готовая замена `docs/client-guide.md`
для того же MR: добавлен раздел «Сетевые операции operations-v1», сохранён пример REQ-73-1.
`docwriter.json` фиксирует `status: documented` и `target_files: docs/client-guide.md`;
`doc-review.md:3,5,11` уточняет, что сборки, сокетные тесты и живые примеры не запускались,
проверка статическая, а оркестратор применяет руководство в MR. В текущем рабочем дереве
`docs/client-guide.md` (122 строки) ещё не содержит раздела operations-v1; подготовленный
раздел находится в `client-guide.md:127`.

## 2. Что изменилось в устройстве

```mermaid
flowchart LR
  subgraph Before["Было"]
    C1["STOMP-клиент"] -->|"CONNECT / DISCONNECT"| R1["BrokerServer reactor"]
    R1 --> S1["StompConnection: handshake + framing"]
    A1["Локальное C++-приложение"] --> CO1["Connection / Session"]
    CO1 --> E1["Exchange"]
  end
  subgraph After["Стало (REQ-73-2)"]
    C2["STOMP-клиент"] -->|"CONNECT + operations-v1"| R2["BrokerServer reactor"]
    R2 --> S2["StompConnection: capability, service SUBSCRIBE, admission, correlation"]
    BD2["BrokerDependencies.exchange"] --> S2
    S2 -->|"submit"| W2["4 worker"]
    W2 --> CO2["Connection / Session"]
    CO2 --> E2["Exchange"]
    S2 -->|"receiveWireNoWait"| CN2["Consumer"]
    S2 -->|"enumerateBounded"| QB2["QueueBrowser"]
    QB2 --> DS2["DeliveryState::snapshotBounded"]
  end
  classDef new fill:#e8f4ff,stroke:#2b6cb0,color:#1a365d;
  class S2,BD2,W2,CN2,QB2,DS2 new;
```

- **Появилось:** `BrokerDependencies.exchange` — внедрение существующего ядра, а не новая внешняя зависимость (`BrokerServer.h:48`; `BrokerServer.cpp:287-290`; `proposal.md:31-34`).
- **Появилось:** путь `operations-v1` в `StompConnection` — согласование, служебные назначения, разбор команды, допуск и терминальный `MESSAGE` (`StompConnection.cpp:113-116,508-520,704-738,792-837`).
- **Появилось:** ограниченные операции ядра — `Consumer::receiveWireNoWait`, `QueueBrowser::enumerateBounded`, `DeliveryState::snapshotBounded` (`Consumer.h:22-36`; `Consumer.cpp:82-98`; `QueueBrowser.h:10-12`; `QueueBrowser.cpp:11-14`; `Destination.h:58-60`; `Destination.cpp:284-301`).
- **Появилось:** тестовые точки наблюдения и общий аллокатор идентификаторов; они доступны только под `ENABLE_TESTS` (`BrokerServer.h:24-52`; `StompConnection.h:14-18`).
- **Изменило границу:** транспорт больше не выполняет прикладную операцию сам, а передаёт типизированную команду в существующие `Connection` и `Session`; кадры не привязываются к журналу хранения (`design.md:4-10`; `proposal.md:31-34`).
- **Удалено:** удаляемых публичных файлов или типов в Scope нет; путь REQ-73-1 сохраняется (`tasks.md:37-51`; `proposal.md:28-30`).

## 3. Изменённый сценарий

```mermaid
sequenceDiagram
  autonumber
  participant C as Клиент
  participant T as StompConnection
  participant W as Worker ядра
  C->>T: CONNECT + x-tinymq-capabilities: framing-v1,operations-v1
  T-->>C: CONNECTED + те же токены
  C->>T: SUBSCRIBE /_tinymq/operations-v1/results (id, ack:auto, receipt)
  T-->>C: RECEIPT установки подписки
  C->>T: SEND /_tinymq/operations-v1/commands (receipt=ID, x-tinymq-operation, session, TMQ1)
  T-->>C: RECEIPT ID (после допуска и резерва)
  T->>W: execute(Command)
  W-->>T: Completion (result, body, session)
  T-->>C: MESSAGE x-tinymq-command-id=ID, x-tinymq-result=...
  Note over C,T: Для RECEIVE сначала MESSAGE доставки, затем терминальный MESSAGE
  C->>T: DISCONNECT + receipt
  T-->>C: RECEIPT + flush, затем EOF
```

Новое в сценарии — согласование профиля до команд, одна служебная подписка на TCP,
разделение `RECEIPT` и терминального `MESSAGE`, корреляция по `x-tinymq-command-id`,
адресация сессии через `x-tinymq-session` и правило `unknown` при потере ответа
(`spec.md:8-27`; `design.md:30-43,158-172,487-508`; `StompConnection.cpp:792-845`).

## 4. Связь с намерением

| Сценарий дельты | Где реализовано | Свидетельство шлюза |
|---|---|---|
| `SessionAndReceiptIsolation` (`spec.md:32`) | `StompConnection.cpp:508-520,704-738`; `design.md:12-24` | `WireContractTest.SessionAndReceiptIsolation`; `m14-tests.log:285-286`; финальные журналы — 192 теста |
| `OperationsCapability` (`spec.md:39`) | `StompConnection.cpp:792-837`; `design.md:54-66` | `WireContractTest.OperationsCapability`; `m14-tests.log:283-284` |
| `CommitReplyLost` (`spec.md:45`) | `StompConnection.cpp:717-724,730-738`; `design.md:40-43`; ADR-0010 | `WireContractTest.CommitReplyLost`; `m14-tests.log:299-300` |
| `SendAndAckReplyLost` (`spec.md:51`) | `StompConnection.cpp:613-620,669-673`; `design.md:40-43` | `WireContractTest.SendAndAckReplyLost`; `m14-tests.log:301-302` |
| `CommandAdmissionAndBudget` (`spec.md:57`) | `StompConnection.cpp:704-728`; `design.md:150-172` | `WireContractTest.CommandAdmissionAndBudget`; `m14-tests.log:293-294` |
| `OperationsEncoding` (`spec.md:63`) | `StompConnection.cpp:232-280,508-590`; `design.md:226-324` | `WireContractTest.OperationsEncoding`; `m14-tests.log:287-288` |
| `NetworkAcknowledgeModes` (`spec.md:69`) | `StompConnection.cpp:600-620`; `design.md:409-459` | `WireContractTest.NetworkAcknowledgeModes`; `m14-tests.log:289-290` |
| `BoundedBrowseAndStop` (`spec.md:75`) | `StompConnection.cpp:653-657,686-689`; `Consumer.cpp:82-98`; `Destination.cpp:284-301`; `design.md:487-508,536-575` | `WireContractTest.BoundedBrowseAndStop`; `m14-tests.log:295-296` |
| `OperationsResourceLimits` (`spec.md:81`) | `StompConnection.cpp:629,675-682`; `QueueBrowser.cpp:11-14`; `design.md:460-485,510-534` | `WireContractTest.OperationsResourceLimits`; `m14-tests.log:297-298` |
| `DeliveryHotPathBudget` (`spec.md:87`) | `NfrGateTest.DeliveryHotPathBudget`; `nfr.md:17-34` | 15 путей `pass`; максимум `+2.194%` CPU/op; CV до `4.43%`; `nfr-result.json:9-20` |
| `WireOperationsBaseline` (`spec.md:93`) | ручной `WireOperationsProfile`; `nfr.md:36-46` | `wire-verification.json:8-9`: `status: awaiting_owner`, `technical_verdict: passed`; приёмка baseline — отдельно |
| `NetworkOperationMatrix` (`spec.md:105`) | `StompConnection.cpp:508-690`; `design.md:325-408` | `WireContractTest.NetworkOperationMatrix`; `m14-tests.log:291-292` |

**Финальные журналы проверок и DocWriter на subject `17a33e9a97df7d5a9a6cf4bb26721d012db63f2944d590130c05e0fba613372b`:**

| Шлюз | Наблюдение в журнале | Источник |
|---|---|---|
| reviewer | `technical_verdict: passed`; `[ PASSED ] 192 tests`; 2026-12-12T16:56:17Z | `check-reviewer-final.json` |
| nfr | 15 путей `pass`; максимум `+2.194%` CPU/op; wire: non-persistent CV `0.918%`, persistent CV `1.364%`, 0 ошибок; 2026-12-12T17:13:15Z | `check-nfr-final.json`; `nfr.md:23-46`; `nfr-result.json:9-28` |
| conformance | `technical_verdict: passed`; `[ PASSED ] 192 tests`; 2026-12-12T17:17:43Z | `check-conformance-final.json`; `conformance.md:3,5,31-39` |
| security | `approved`; `[ PASSED ] 192 tests`; четыре non-blocking наблюдения; 2026-12-12T17:28:33Z | `check-security-final.json`; `security.md:3-8,75-102` |
| DocWriter | `status: documented`; OpenSpec validate: 0 ошибок, 2 предупреждения; отпечатки до и после совпали; только статическая проверка | `docwriter.json`; `doc-review.md:5,11`; `doc-check.log` |

Построчные ссылки на `WireContractTest` в таблице выше даны по M-14-логу
(`m14-tests.log:280-303`); финальные журналы на subject `17a33e9...` содержат
`[ PASSED ] 192 tests` каждый (`check-reviewer-final.json`, `check-conformance-final.json`,
`check-security-final.json`).

**Граница свидетельств:** `WireOperationsBaseline` измерен и имеет `technical_verdict: passed`, но
`status: awaiting_owner`; по спецификации первый baseline становится baseline только после
отдельной приёмки `Owner` (`spec.md:93-97`; `tasks.md:20-22`; `nfr.md:54-55`). Conformance прямо
пишет, что две ветки реализации не были динамически вынуждены тестами: частичный отказ `dups-ok`
после первого ACK и нехватка свободного бюджета допуска без занятой команды; отчёт не выдаёт их
за проверенные (`conformance.md:23-27`). Security записывает четыре non-blocking наблюдения:
учёт завершающего NUL в бюджете метаданных, неограниченное создание постоянных назначений,
хрупкое разыменование `_wireRecoverReturns` и отсутствие грамматики у `receipt` в `DISCONNECT`
(`security.md:80-102`). DocWriter не запускал сборки, сокетные тесты и живые примеры; его проверка
статическая (`doc-review.md:5`).

## 5. Точки решения

| Развилка | Что выбрано | Кто решил | Источник |
|---|---|---|---|
| Как представить прикладные операции поверх STOMP | Согласуемый профиль `operations-v1`: одна служебная подписка, служебный SEND и TMQ1 вместо раскладки по нативным кадрам | `Owner` R1; ADR-0011 | `ADR-0011:3,16-30`; `design.md:45-66`; `tasks.md:116` |
| Как разделить обработку кадра и исход операции | Штатный `RECEIPT` подтверждает обработку кадра; исход приходит отдельным терминальным `MESSAGE` | `Owner` v0.5 | `tasks.md:116`; `owner-v05.json`; `spec.md:24-27` |
| Сколько команд держать на одном TCP | Одна команда в работе; вторая корректная получает `busy`, а при нехватке места под пару отказа TCP закрывается | `Owner` v0.5 | `tasks.md:116`; `owner-v05.json`; `design.md:158-170`; `spec.md:25-27` |
| Что делать с `x-tinymq-session` при неизвестной операции | Не отражать синтаксически пригодный session в `invalid-argument`; сохранять корреляцию только для распознанных сессионных операций | Reviewer M-14; исправление принято | `m14-review.md` (находки 1-2); `StompConnection.cpp:508-520`; тест `OperationsEncoding` |
| Принимать ли первый сетевой baseline | Измерение выполнено, но baseline остаётся `awaiting_owner` и требует отдельного решения | `Owner`, решение ожидается | `tasks.md:20-22`; `wire-verification.json:8-9`; `nfr.md:54-55` |
| Что делать с non-blocking наблюдениями Security | Записаны как наблюдения вне этого среза; отдельной задачи в пакете нет | шлюз Security | `security.md:75-102`; `security.json` |

**История возвратов.** Финальные журналы не являются первыми: `check-4c5773505a7e40839c128fcccf83fbef.json`
фиксирует `rejected` conformance на subject `f12f669d...`; `check-3fe6786dd0f045958cc0be86c1c1c03e.json`
и `check-0b41988962274180815ce91fed02f7e9.json` — `rejected` reviewer на subject `0925ee8f...`,
после чего `check-f11eba7daa09430aa699c472a1aaa564.json` на том же subject дал `passed`.
`check-48cc3c4b33f941fa88f288bce00b80f8.json` — `unobserved` NFR с находкой `noisy`
`Transacted_Batch_NonPersistent/10` `+7.878%`; финальный замер `nfr-result.json` даёт `+2.194%`
и `findings: {}`. M-14 исправил эхо session для неизвестной операции, M-16 — только
предупреждения компилятора (`m14-review.md`; `m16-review.md`).

## 6. Цена отката

- **Откатывается:** снимается согласование расширения сетевых операций и остаётся профиль REQ-73-1; локальный API и существующие записи хранилища остаются совместимыми (`design.md:794-799`).
- **Требует проверки при откате:** после инъекции отказа нужно прогнать проверку восстановления ADR-0010 до возврата сетевого профиля (`design.md:798-799`).
- **Уже необратимо:** принятый commit устанавливает решение журнала ядра независимо от доставки ответа клиенту; откат снимает сетевой профиль, но не отменяет уже принятые ядром persistent-публикации и решения commit (`design.md:27-28`; ADR-0010).
- **Класс обратимости** (Стандарт 21): контролируемое. Код и профиль откатываются без миграции формата хранения (`proposal.md:31-34`; `design.md:796-797`), но внешние эффекты уже допущенных операций откат не стирает.

## 7. Демонстрация

Отдельного сетевого CLI для запуска брокера нет: `BrokerServer::startLoopback()` вызывается
встраивающим приложением, а готовый независимый peer и проверки находятся в
`tests/WireContractTest.cpp` (`client-guide.md:138-143,203-217`). Ниже — сценарий, который
запускает человек. В песочнице модели эти команды не исполнялись.

**Поведенческий red** зафиксирован на базе `7b63fca`. Два теста REQ-73-1
прошли, десять сценариев `operations-v1` получили `ERROR capability` вместо
успешного согласования. В журнале AEF эта проверка связана с blob
`ba2d6a5f469426292985422f013daeea9bd530f9` защищённого теста.

**Проверка реализации** из корня checkout с данным изменением.

```sh
cmake --preset debug
cmake --build --preset debug --parallel
./cmake-build-debug/tiny_mq --gtest_filter='WireContractTest.*'
./cmake-build-debug/tiny_mq --gtest_filter='-*Bench*'
```

Ожидаемое наблюдение по журналам: первый запуск — 12 тестов `WireContractTest`, все `OK`
(`m14-tests.log:280-303`); второй — `[ PASSED ] 192 tests` из 30 наборов
(`m14-tests.log`, конец файла; `check-reviewer-final.json`, `check-conformance-final.json`,
`check-security-final.json`). Что смотреть в сценариях:

- `OperationsCapability` — CONNECTED с точными `framing-v1,operations-v1`; неверная служебная подписка даёт `ERROR syntax` (`spec.md:39-43`).
- `SessionAndReceiptIsolation` — две сессии на одном TCP; ответы связаны с командой и сессией; чужой handle отклоняется (`spec.md:32-37`).
- `CommitReplyLost` и `SendAndAckReplyLost` — дочерний процесс завершается с кодом 72, а повторное открытие хранилища показывает ожидаемое состояние (`spec.md:45-56`).
- `CommandAdmissionAndBudget` — вторая команда получает `busy`, а при бюджете на один байт меньше пара отказа не публикуется и TCP закрывается (`spec.md:57-61`).
- `BoundedBrowseAndStop` — после исчерпания browse возвращает 0; stop закрывает TCP и слушатель до освобождения worker (`spec.md:75-79`).

Демонстрация становится свидетельством только после того, как её выполнит человек; до этого
она остаётся воспроизводимым сценарием, а не наблюдением этой стадии.
