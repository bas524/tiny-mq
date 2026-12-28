# Объяснение изменения — 91 «Покрытие сохранения пользовательских заголовков при send и commit»

> **Это вход человеческого решения** (AEF, Стандарт 4), а не подтверждение корректности. Здесь нет
> вердикта: результаты проверок приведены по ссылкам, каждое утверждение несёт источник.
>
> Класс документа: **K4 — историческое знание** после приёмки (до приёмки — рабочий вход решения).

- **Постановка:** `openspec/changes/91-follow-up-10-plan/proposal.md:1-20`
- **Адресат решения:** Owner — `openspec/changes/91-follow-up-10-plan/proposal.md:2`
- **Дельта:** `openspec/changes/91-follow-up-10-plan/specs/jakarta-message-contract/spec.md:5-15`
- **Проект:** `openspec/changes/91-follow-up-10-plan/design.md:1-70`
- **Пакеты проверок:** `handoffs/current/91/runtime-output/reviewer/result.json`, `handoffs/current/91/runtime-output/nfr/result.json`, `handoffs/current/91/runtime-output/conformance/result.json`, `handoffs/current/91/runtime-output/security/result.json`, `handoffs/current/91/runtime-output/docwriter/result.json`; логи и XML — в тех же каталогах.
- **Составлено:** стадия объяснения, `claude-deepseek-flash`, 2026-12-25 — независимо от автора.

## 1. Что изменится в поведении

**Для пользователя продукта — ничего.** Продуктовый код (`server/src`, `clients`) не изменён; дифф ограничен `tests/MessageContractTest.cpp` и служебными файлами изменения (`openspec/changes/91-follow-up-10-plan/design.md`, `openspec/changes/91-follow-up-10-plan/.openspec.yaml`) — `handoffs/current/91/runtime-output/nfr/tmp/git-diff-stat.log:1-9`; `handoffs/current/91/runtime-output/docwriter/logs/scope-check.log:1-17`; `handoffs/current/91/runtime-output/docwriter/result.json:4-5`. Меняется только то, что теперь проверяется.

| Что увидят иначе | Было | Стало | Источник |
|---|---|---|---|
| Проверка пользовательских заголовков при send и commit | `V03DeliveryAndTransaction` проверял бинарный correlation ID, но не `replyTo` и `type` | Добавлен `MessageContractTest.FollowUp10_plan`: для persistent/non-persistent и AUTO_ACKNOWLEDGE/SESSION_TRANSACTED проверяются `JMSCorrelationID`, `JMSReplyTo`, `JMSType` после send и commit | `openspec/changes/91-follow-up-10-plan/specs/jakarta-message-contract/spec.md:5-15`; `openspec/specs/jakarta-message-contract/spec.md:10-25,41-45`; `tests/MessageContractTest.cpp:123-159,466-555`; `openspec/changes/91-follow-up-10-plan/proposal.md:6,9` |
| Явный persistent путь через запись v03 | Базовый блок `FollowUp10_plan` задаёт только строковые `correlationId`, `replyTo`, `type` и не задаёт `destination`, свойства или расширенное тело; по условию `extended` (`server/src/message/Message.cpp:165-166`) и выбору магического байта (`server/src/message/Message.cpp:174`) сериализуется `0x02` | Q1-блок задаёт непустой `destination`, перед send проверяет `toBytes().front() == 0x03` и после send/commit сверяет корреляцию, `replyTo`, `type`, режим доставки и `destination` | `openspec/changes/91-follow-up-10-plan/design.md:66-68`; `tests/MessageContractTest.cpp:483-489,508-554`; `server/src/message/Message.cpp:165-166,174`; `server/src/message/Message.h:301`; `handoffs/current/91/runtime-output/analyst/result.json:8-17` |

**Что НЕ изменилось, хотя можно было ожидать:**

- Продуктовый API, формат сообщения/хранилища и поведение `Producer::send`, `Producer::dispatch`, `Destination::save` и `Session::commit` — `handoffs/current/91/runtime-output/nfr/result.json:2-4`; `handoffs/current/91/runtime-output/docwriter/result.json:4-5`; `openspec/changes/91-follow-up-10-plan/design.md:4`.
- Принятое требование `REQ-70-1` и ADR-0008 не переписывались — `openspec/changes/91-follow-up-10-plan/proposal.md:11-12`; `openspec/changes/91-follow-up-10-plan/design.md:4-28`.
- Проверка режима доставки `EXPECT_EQ(received->reliability, persistence)` сохранена: она согласуется с закреплённым `JMSDeliveryMode` из `REQ-70-1` и не заменяет покрытие v03 из Q1 — `openspec/changes/91-follow-up-10-plan/design.md:69-70`; `tests/MessageContractTest.cpp:480,499,545`; `handoffs/current/91/runtime-output/analyst/result.json:20-25`.

## 2. Что изменилось в устройстве

Границы продукта и ADR не затронуты: продуктовый код не менялся (`handoffs/current/91/runtime-output/nfr/tmp/git-diff-stat.log:1-9`; `handoffs/current/91/runtime-output/docwriter/logs/scope-check.log:1-13`). Схема показывает, что добавлено в проверке поверх неизменных границ.

```mermaid
flowchart LR
    subgraph P [Продукт — без изменений]
        S["Producer::send"] --> D["Producer::dispatch<br/>Producer.cpp:99-128"]
        D -->|AUTO_ACKNOWLEDGE| SV["Destination::save<br/>Destination.cpp:600-620"]
        D -->|SESSION_TRANSACTED| TB["буфер транзакции<br/>Producer.cpp:117-124"]
        TB -->|Session::commit| SV
        SV -->|PERSISTENT + storage| ST["Destination::persist<br/>Destination.cpp:552-558"]
        SV -->|NOT_PERSISTENT| Q0["очередь"]
        ST --> B["Message::toBytes<br/>0x02 или 0x03<br/>Message.cpp:165,174"]
    end
    subgraph T [Проверка — добавлено в tests/MessageContractTest.cpp]
        F["FollowUp10_plan:<br/>4 сочетания<br/>строки 467-506"] -.->|send / commit| D
        Q["Q1-блок:<br/>PERSISTENT + непустой destination<br/>строки 508-554"] -.->|toBytes front == 0x03| B
    end
    classDef unchanged fill:#f6f6f6,stroke:#777,color:#222;
    classDef added fill:#dcf5dc,stroke:#287a28,stroke-width:2px,color:#111;
    class S,D,SV,TB,ST,B,Q0 unchanged;
    class F,Q added;
```

- **Добавлено (проверка):** `MessageContractTest.FollowUp10_plan` — `tests/MessageContractTest.cpp:466-555`; изоляция и очистка хранилища через `CurrentTestSuiteStorageDir`/`RemoveTestStorageDir` — `tests/MessageContractTest.cpp:468-469,506,511-512,552`; `tests/TestHelper.h:15-27`.
- **Не изменилось (продукт):** `Producer::send -> Producer::dispatch` и сброс `_cachedStorageBytes` — `server/src/session/Producer.cpp:99-128`; `Destination::save`/`persist` — `server/src/routing/Destination.cpp:552-558,600-620`; поля заголовков и методы доступа — `server/src/message/Message.h:196-220`.
- **Инвариант ADR-0008:** «Два представления заголовков всегда синхронны. Любая правка поля `jmsHeaders` после сериализации обязана сопровождаться правкой `_cachedStorageBytes`» — `arch/0008-header-and-cached-bytes-invariant.md:42-43`; чек-лист ревью требует персистентный случай — `arch/0008-header-and-cached-bytes-invariant.md:61-64`. Продуктовых правок `jmsHeaders` в диффе нет — `handoffs/current/91/runtime-output/reviewer/result.json:4`.
- **Граница формата:** Q1-блок наблюдает `toBytes().front() == 0x03` как покрытие persistent-пути, а не как отдельный контракт внутреннего формата — `openspec/changes/91-follow-up-10-plan/design.md:66-68`; `tests/MessageContractTest.cpp:510,531-535`.

## 3. Изменённый сценарий

Продуктовый порядок send/commit не менялся (`openspec/changes/91-follow-up-10-plan/design.md:4`). Добавлен сценарий проверки, который проходит по существующему жизненному циклу.

```mermaid
sequenceDiagram
    participant T as MessageContractTest.FollowUp10_plan
    participant S as Session
    participant P as Producer
    participant Q as Queue/Exchange
    participant C as Consumer
    loop 4 сочетания mode × persistence [tests:474-504]
        T->>S: createTextMessage(text, persistence)
        T->>T: setCorrelationId / replyTo / setType (483-489)
        T->>P: send(outbound) (490)
        alt mode == SESSION_TRANSACTED
            P->>S: stage copy (Producer.cpp:117-124)
            T->>S: commit() (491-493)
            S->>Q: публикация после commit
        else mode == AUTO_ACKNOWLEDGE
            P->>Q: Destination::save (Producer.cpp:126)
        end
        T->>C: recv(500000) (494)
        C-->>T: received (ASSERT_NE, 495)
        T->>T: assert correlationId / replyTo / type / reliability (496-499)
        opt mode == SESSION_TRANSACTED
            T->>S: commit() (500-502)
        end
    end
    rect rgb(235, 248, 235)
        Note over T,Q: Q1-блок PERSISTENT + непустой destination [tests:508-554]
        loop mode AUTO_ACKNOWLEDGE or SESSION_TRANSACTED [tests:517-550]
            T->>T: destination = queue URI, toBytes().front() == 0x03 (531-535)
            T->>P: send(persistent) (536)
            alt mode == SESSION_TRANSACTED
                T->>S: commit() (537-539)
            end
            T->>C: recv(500000) (540)
            C-->>T: received (ASSERT_NE, 541)
            T->>T: assert correlationId / replyTo / type / reliability / destination (542-546)
            opt mode == SESSION_TRANSACTED
                T->>S: commit() (547-549)
            end
        end
    end
```

Что нового в сценарии и почему: дельта `REQ-91-1` требует четыре сочетания режима сессии и персистентности и прямо включает persistent путь через запись v03 (`openspec/changes/91-follow-up-10-plan/specs/jakarta-message-contract/spec.md:13-14`). Существующий `V03DeliveryAndTransaction` проверяет бинарный correlation ID (`tests/MessageContractTest.cpp:139,149`), а новый тест сверяет три пользовательских заголовка (`tests/MessageContractTest.cpp:496-498,542-544`). В транзакционных сессиях commit выполняется перед получением (`tests/MessageContractTest.cpp:491-493,537-539`); после получения тест также вызывает commit (`tests/MessageContractTest.cpp:500-502,547-549`). Для хранилища используются существующие средства `TestHelper` (`tests/TestHelper.h:15-27`; `tests/MessageContractTest.cpp:468-469,511-512,552`).

## 4. Связь с намерением

В таблицах раздела пути логов `reviewer/...`, `conformance/...`, `security/...` указаны от `handoffs/current/91/runtime-output/`.

| Требование спецификации | Чем закрыто | Чем подтверждено |
|---|---|---|
| `REQ-91-1` — «Покрытие сохранения пользовательских заголовков при send и commit» (`openspec/changes/91-follow-up-10-plan/specs/jakarta-message-contract/spec.md:5-6`) | `tests/MessageContractTest.cpp:466-555` (`MessageContractTest.FollowUp10_plan`: четыре сочетания + Q1 v03-блок) | `MessageContractTest.FollowUp10_plan`; `handoffs/current/91/runtime-output/reviewer/verify.log:1-11`; `reviewer/verify-suite.log:46-48`; `reviewer/verify-nonnetwork.log:622-624`; `conformance/verify-followup10.log:3-13`; `conformance/verify-message-contract.log:48-50`; `conformance/verify-nonnetwork.log:622-624`; `security/followup10.log:1-11`; `security/headers.log:46-48`; `security/nonnetwork.log:620-622` |
| Принятое `REQ-70-1` — сохранение `JMSCorrelationID`, `JMSReplyTo`, `JMSType` (`openspec/specs/jakarta-message-contract/spec.md:10-25`) | существующие `Message::Headers` и путь `Producer::dispatch`/`Destination` (`server/src/message/Message.h:196-220`; `server/src/session/Producer.cpp:99-128`; `server/src/routing/Destination.cpp:552-558,600-620`) | существующие `MessageContractTest.CrossLanguageEnvelope` и `V03DeliveryAndTransaction` (`tests/MessageContractTest.cpp:67,123-159`) и новый `FollowUp10_plan` (`tests/MessageContractTest.cpp:466-555`) |
| `REQ-70-1`, сценарий `V03DeliveryAndTransaction` — persistent путь через v03 (`openspec/specs/jakarta-message-contract/spec.md:41-45`) | Q1-блок: непустой `destination` и `ASSERT_EQ(serialized.front(), 0x03)` (`tests/MessageContractTest.cpp:531-535`) | `MessageContractTest.FollowUp10_plan`; `handoffs/current/91/runtime-output/reviewer/result.json:2-4`; `handoffs/current/91/runtime-output/conformance/result.json:2-4` |
| ADR-0008 — синхронность заголовков и кэша (`arch/0008-header-and-cached-bytes-invariant.md:42-43`) | продуктовый код не менялся; `Producer::dispatch` очищает `_cachedStorageBytes` после назначения заголовков провайдера (`server/src/session/Producer.cpp:100-115`) | `handoffs/current/91/runtime-output/reviewer/result.json:2-4`; `handoffs/current/91/runtime-output/nfr/result.json:2-4` |

**Наблюдаемые результаты проверок**

| Роль / шлюз | Наблюдаемый результат | Источник |
|---|---|---|
| Reviewer | `technical_verdict: passed`, `questions: []`; `FollowUp10_plan` — PASS; `MessageContractTest.*` + `MessageHeadersTest.*` — 14/14; не-сетевой набор — 183/183; `trace.py sdd` и `trace.py tests` — 0 ошибок | `handoffs/current/91/runtime-output/reviewer/result.json:2-4`; `reviewer/verify.log:1-11`; `reviewer/verify-suite.log:46-48`; `reviewer/verify-nonnetwork.log:622-624` |
| NFR | `technical_verdict: passed`, горячий путь не затронут (N/A); контроллерный AB-замер: `technical_verdict: passed`, отклонение CPU в сценарии `Transacted_Batch_NonPersistent/100` — +1.41% | `handoffs/current/91/runtime-output/nfr/result.json:2-4`; `handoffs/current/91/runtime-output/mini-pc-2/retained/verification.json:440-470,544` |
| Conformance | `technical_verdict: passed`; Debug-сборка с clang-tidy — 90/90 шагов; `FollowUp10_plan` — PASS; 14/14; 183/183; `trace.py` — 0 ошибок | `handoffs/current/91/runtime-output/conformance/result.json:2-4`; `conformance/verify-build.log:1-5`; `conformance/verify-followup10.log:3-13`; `conformance/verify-message-contract.log:48-50`; `conformance/verify-nonnetwork.log:622-624`; `conformance/trace-sdd.log:1`; `conformance/trace-tests.log:1` |
| Security | роль: `technical_verdict: not_applicable` (изменение вне области безопасности); в логах роли: `FollowUp10_plan` — PASS, 14/14, 183/183 | `handoffs/current/91/runtime-output/security/result.json:2-5`; `security/followup10.log:1-11`; `security/headers.log:46-48`; `security/nonnetwork.log:620-622` |
| Docwriter | `technical_verdict: passed`, `product_delta: null`; `openspec.py validate` — 0 ошибок, 2 несвязанных предсуществующих предупреждения | `handoffs/current/91/runtime-output/docwriter/result.json:2-5`; `docwriter/logs/openspec-validate.log:1-3` |
| Producer | `technical_verdict: paused`, `wait_reason: environment`; сборка и тесты не выполнялись автором, `cpp-reviewer` передан контроллеру | `handoffs/current/91/runtime-output/producer/result.json:2-9` |

Ограничение наблюдаемого объёма: в песочнице модели не запускались `WireContractTest` и benchmark-тесты; их выполняет доверенный контроллер — `handoffs/current/91/runtime-output/reviewer/result.json:4`; `handoffs/current/91/runtime-output/conformance/result.json:4`; `handoffs/current/91/runtime-output/security/result.json:5`.

## 5. Точки решения

| Развилка | Что выбрано | Кто решил | Источник |
|---|---|---|---|
| Q1: должен ли `FollowUp10_plan` явно проходить через запись v03 в persistent-случае? В базовом блоке только строковые заголовки, и при пустом `destination` сериализация выбирает `0x02` | Классифицировано как пробел защищённой проверки уже принятого `REQ-70-1`: добавить в тот же тест Q1-блок с непустым `destination`, проверкой `toBytes().front() == 0x03` и сверкой трёх заголовков после send/commit в обоих режимах; исходные четыре сочетания сохранить, отдельную матрицу форматов не вводить | Analyst (классификация `protected_test_gap`); зафиксировано в `design.md` Technical corrections 0.2; реализовано Test Author | `handoffs/current/91/runtime-output/analyst/result.json:8-18`; `handoffs/current/91/runtime-output/test_author/result.json:2-4`; `openspec/changes/91-follow-up-10-plan/design.md:66-68`; `tests/MessageContractTest.cpp:508-554`; `server/src/message/Message.cpp:165-166,174` |
| Q2: входит ли в критерий проверка сохранения режима доставки, хотя THEN перечисляет три заголовка? | Оставить `EXPECT_EQ(received->reliability, persistence)`: она соответствует закреплённому `JMSDeliveryMode` из `REQ-70-1`, не требует правки THEN и не заменяет покрытие v03 | Analyst (классификация `agreed_decision`); зафиксировано в `design.md` Technical corrections 0.2 | `handoffs/current/91/runtime-output/analyst/result.json:20-25`; `openspec/changes/91-follow-up-10-plan/design.md:69-70`; `openspec/specs/jakarta-message-contract/spec.md:11-13`; `tests/MessageContractTest.cpp:480,499,545` |
| Producer не смог собрать проект из-за отсутствия каталогов сборки; как подтверждать cpp-проверки? | `paused` с `wait_reason: environment`; `cpp-reviewer` передан доверенному контроллеру; сборки и тесты выполнены Reviewer, Conformance и Security | Producer / контроллер (операционная маршрутизация) | `handoffs/current/91/runtime-output/producer/result.json:2-9`; `handoffs/current/91/runtime-output/reviewer/result.json:2-4`; `handoffs/current/91/runtime-output/conformance/result.json:2-4`; `handoffs/current/91/runtime-output/security/result.json:2-5` |
| Расширять ли изменение на продуктовый код, формат или новое требование? | Нет: изменение только тестовое, границы продукта и ADR сохранены; новых решений Owner в пакете нет | Постановка и ограничения задачи; Analyst подтвердил, что Q1 — пробел покрытия, а не новый выбор Owner | `openspec/changes/91-follow-up-10-plan/proposal.md:11-12`; `openspec/changes/91-follow-up-10-plan/design.md:4,66-68`; `openspec/changes/91-follow-up-10-plan/tasks.md:27-29`; `handoffs/current/91/runtime-output/analyst/result.json:8-17` |

В наблюдаемых артефактах нет остановки `paused` с вопросом к Owner: единственный `paused` — у Producer по `environment` (`handoffs/current/91/runtime-output/producer/result.json:2-9`); `Owner decisions` в пакете пуст (`openspec/changes/91-follow-up-10-plan/tasks.md:27-29`).

## 6. Цена отката

- **Откатывается:** изолированная реализация — тестовый блок `FollowUp10_plan` и служебные правки пакета изменения (`openspec/changes/91-follow-up-10-plan/design.md`, `openspec/changes/91-follow-up-10-plan/.openspec.yaml`); исходные свидетельства и принятые контракты сохраняются — `openspec/changes/91-follow-up-10-plan/design.md:30-31`; `handoffs/current/91/runtime-output/nfr/tmp/git-diff-stat.log:1-9`.
- **Уже необратимо:** нет. Продуктовый код, формат данных, публичный API и хранимые записи не менялись — `handoffs/current/91/runtime-output/nfr/tmp/git-diff-stat.log:1-9`; `handoffs/current/91/runtime-output/docwriter/result.json:4-5`.
- **Класс обратимости** (Стандарт 21): **обратимое** — откат сводится к отмене тестовых и служебных правок; полномочий на приёмку, архив и слияние у стадии нет (R2) — `openspec/changes/91-follow-up-10-plan/tasks.md:4`; `openspec/changes/91-follow-up-10-plan/design.md:30-31`.

## 7. Демонстрация

Не применимо: продуктовое поведение не изменилось (`handoffs/current/91/runtime-output/docwriter/result.json:4-5`), поэтому сценария «до и после» для пользователя нет. Для запуска самой регрессионной проверки используется команда из `PROJECT.md:61` (`./cmake-build-debug/tiny_mq --gtest_filter=MessageContractTest.FollowUp10_plan`); это проверка, а не пользовательская демонстрация.
