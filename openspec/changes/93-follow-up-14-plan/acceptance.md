# Объяснение изменения — 93 FollowUp14_plan

> **Это вход человеческого решения** (AEF, Стандарт 4), а не подтверждение корректности.
> Здесь описано, что меняется в свидетельствах и что остаётся неизменным в продукте.

- **Постановка:** `openspec/changes/93-follow-up-14-plan/proposal.md`
- **Дельта:** `openspec/changes/93-follow-up-14-plan/specs/jakarta-message-contract/spec.md:5-15`
- **Первичное требование:** `openspec/specs/jakarta-message-contract/spec.md:10-26` (`REQ-70-1`)
- **Архитектурный инвариант:** `arch/0008-header-and-cached-bytes-invariant.md:42-64`
- **Адресат решения:** Owner, Александр Бычук — `openspec/changes/93-follow-up-14-plan/proposal.md:2`
- **Записи стадий:** `handoffs/current/93/runtime-output/reviewer/result.json`,
  `handoffs/current/93/runtime-output/conformance/result.json`,
  `handoffs/current/93/runtime-output/nfr/result.json`,
  `handoffs/current/93/runtime-output/security/result.json`,
  `handoffs/current/93/runtime-output/docwriter/result.json`
- **Составлено:** `claude-deepseek-flash`, 2026-12-24 — стадия объяснения, независимая от автора

## 1. Что изменится в поведении

**Поведение продукта не меняется.** Изменение добавляет проверку к существующему
принятому поведению и не меняет производственный код, публичный API, wire-команды или
формат хранения. Принятое поведение `REQ-70-1` и ADR-0008 остаются прежними; дельта
добавляет только задачу сопровождения `REQ-93-1` —
`openspec/changes/93-follow-up-14-plan/specs/jakarta-message-contract/spec.md:5-15`,
`openspec/changes/93-follow-up-14-plan/design.md:4`,
`handoffs/current/93/runtime-output/docwriter/result.json:5,16`.

| Что увидят иначе | Было | Стало | Источник |
|---|---|---|---|
| Проверка подсказок через настоящий `Producer` | `DisableHeadersTest` проверял значения по умолчанию и два отдельных отключения — `tests/DisableHeadersTest.cpp:28-87`. `CrossLanguageEnvelope` перебирал четыре сочетания, но вызывал `prepareForJakartaSend` напрямую — `tests/MessageContractTest.cpp:67-119` | `FollowUp14_plan` проходит все четыре сочетания настроек через `Producer`, отправку и `Consumer::recv` | `REQ-93-1`, `openspec/changes/93-follow-up-14-plan/specs/jakarta-message-contract/spec.md:5-15`; `tests/DisableHeadersTest.cpp:89-137` |
| Повторное включение на том же экземпляре | В прежнем наборе не было перехода от отключённой подсказки к повторному включению на том же `Producer` | Для обычного и транзакционного режимов создаётся по одному `Producer`; внутри каждого режима последовательность `(disableID, disableTimestamp)` равна `(true,true) → (false,true) → (true,false) → (false,false)`. Это переключает обе подсказки и проверяет восстановление заголовка | `REQ-93-1`, `openspec/changes/93-follow-up-14-plan/specs/jakarta-message-contract/spec.md:13-14`; `tests/DisableHeadersTest.cpp:95-111,121-133` |
| Режимы доставки | Прежние три теста `DisableHeadersTest` использовали обычную отправку и режим сообщения по умолчанию | Каждое сочетание проверяется при обычной отправке и в `SESSION_TRANSACTED` с последующим `commit`, отдельно для `PERSISTENT` и `NOT_PERSISTENT` сообщений | `REQ-93-1`, `openspec/changes/93-follow-up-14-plan/specs/jakarta-message-contract/spec.md:13-14`; `tests/DisableHeadersTest.cpp:29-87,98-119`; `server/src/message/Message.h:192-193` |
| Наблюдаемые значения | Само правило уже задано `REQ-70-1`: отключённый ID равен `null`, отключённый timestamp равен `0`; в C++ отключённый ID представлен пустой строкой | Новый критерий проверяет те же значения у полученного сообщения: пустой `messageId` или непустой с префиксом `ID:`, `timestamp == 0` или `timestamp > 0` | `REQ-70-1`, `openspec/specs/jakarta-message-contract/spec.md:17-20`; `openspec/changes/93-follow-up-14-plan/proposal.md:6`; `tests/DisableHeadersTest.cpp:121-133` |

**Что не изменилось, хотя можно было ожидать:** логика `Producer::setDisableMessageID`,
`Producer::setDisableMessageTimestamp` и `Producer::dispatch`; выбор между сохранением и
буфером транзакции; инвариант синхронности `jmsHeaders` и `_cachedStorageBytes` —
`server/src/session/Producer.cpp:45-48,99-127`, `arch/0008-header-and-cached-bytes-invariant.md:42-64`.

## 2. Что изменилось в устройстве

Не применяется: архитектурные границы, зависимости и ADR не менялись. Дополняется только
`tests/DisableHeadersTest.cpp`; производственный код и ADR-0008 остаются прежними —
`openspec/changes/93-follow-up-14-plan/design.md:4`,
`handoffs/current/93/runtime-output/docwriter/result.json:5,16`.

## 3. Изменённый сценарий

Не применяется: порядок, протокол и жизненный цикл продукта не менялись. Новая проверка
проходит по уже существующему пути `Producer::dispatch` —
`openspec/changes/93-follow-up-14-plan/design.md:4`, `server/src/session/Producer.cpp:99-127`.

## 4. Связь с намерением

| Требование спецификации | Чем закрыто | Чем подтверждено |
|---|---|---|
| `REQ-93-1` — проверка независимого отключения ID и timestamp через `Producer` | `tests/DisableHeadersTest.cpp:89-137` | `DisableHeadersTest.FollowUp14_plan`; записи и журналы шлюзов ниже |
| `REQ-70-1` — принятое поведение подсказок отключения и представление ID | `server/src/session/Producer.cpp:99-115`; `server/src/message/Message.cpp:297-310` | Существующий контракт `REQ-70-1` и новый сквозной критерий `DisableHeadersTest.FollowUp14_plan` |

```mermaid
flowchart LR
  subgraph NEW["Новое свидетельство — tests/DisableHeadersTest.cpp"]
    T["FollowUp14_plan<br/>4 сочетания × 2 режима × 2 reliability"]:::new
  end

  subgraph SAME["Существующий путь продукта — без изменений"]
    P["Producer<br/>setDisableMessageID / Timestamp"]:::same
    D["Producer::dispatch<br/>назначает заголовки, очищает кэш"]:::same
    Q{"SESSION_TRANSACTED?"}:::same
    S["Destination::save"]:::same
    X["TransactionBuffer"]:::same
    M["Session::commit"]:::same
    U["Destination::preparePublication<br/>сохранение и публикация"]:::same
    R["Consumer::recv<br/>messageId / timestamp"]:::same
  end

  T --> P --> D --> Q
  Q -->|"не SESSION_TRANSACTED"| S
  Q -->|"SESSION_TRANSACTED"| X --> M --> U
  S --> R
  U --> R
  T -.->|"проверяет результат"| R

  classDef new fill:#dbeafe,stroke:#2563eb,stroke-width:2px,color:#111827
  classDef same fill:#f3f4f6,stroke:#6b7280,color:#111827
```

Синий узел — единственное новое свидетельство; серый путь продукта остаётся неизменным.
Источники схемы: `tests/DisableHeadersTest.cpp:90-137`, `server/src/session/Producer.cpp:99-127`,
`server/src/session/Session.cpp:324-433`, `server/src/routing/Destination.cpp:600-655`.

**Что зафиксировано в записях проверок**

- Reviewer: `technical_verdict: approved`; `DisableHeadersTest` — 4/4, включая
  `FollowUp14_plan`; полный набор без `WireContractTest` — 183/183, а сетевые фикстуры
  оставлены доверенному контроллеру — `handoffs/current/93/runtime-output/reviewer/result.json:2-5`,
  `handoffs/current/93/runtime-output/reviewer/criterion.log:11-17`.
- Conformance: `technical_verdict: passed`; защищённый критерий — 1/1, весь
  `DisableHeadersTest` — 4/4 — `handoffs/current/93/runtime-output/conformance/result.json:2-5`,
  `handoffs/current/93/runtime-output/conformance/criterion.log:5-11`.
- НФТ: в журнале две серии — `handoffs/current/93/runtime-output/mini-pc-2/stdout.json:1` завершилась с `exit_code: 1`, затем
  `handoffs/current/93/runtime-output/mini-pc-3/stdout.json:1` — с `exit_code: 0`. Итоговая запись НФТ ссылается на `mini-pc-3` и
  фиксирует максимальную регрессию CPU `+4.2958%` и максимальный CV `4.6298%` —
  `handoffs/current/93/runtime-output/nfr/result.json:2-15`.
- Security: `technical_verdict: not_applicable`; ASan-сборка и `DisableHeadersTest` 4/4
  зафиксированы в записи и журнале — `handoffs/current/93/runtime-output/security/result.json:2-5`,
  `handoffs/current/93/runtime-output/security/test-disable-headers.log:11-17`.
- DocWriter: `status: documented`, `product_delta: null`; `openspec validate` — ошибок 0 —
  `handoffs/current/93/runtime-output/docwriter/result.json:2-16`,
  `handoffs/current/93/runtime-output/docwriter/openspec-validate.log:3-4`.

## 5. Точки решения

| Развилка | Что выбрано | Кто решил | Источник |
|---|---|---|---|
| Менять продукт или только дополнить свидетельства | Не менять продукт; добавить только тест `FollowUp14_plan` | Постановка и Owner | `openspec/changes/93-follow-up-14-plan/proposal.md:5-9`; `openspec/changes/93-follow-up-14-plan/design.md:4`; `handoffs/current/93/runtime-output/docwriter/result.json:5,16` |
| Проверять через настоящий `Producer` или через прямой `prepareForJakartaSend` | Через `Producer` и фактическую отправку/получение; прямой помощник уже покрыт `CrossLanguageEnvelope` | Постановка `REQ-93-1` | `openspec/changes/93-follow-up-14-plan/specs/jakarta-message-contract/spec.md:13`; `tests/MessageContractTest.cpp:74-86`; `tests/DisableHeadersTest.cpp:107-133` |
| Какие пути доставки включить | Обычную отправку и `SESSION_TRANSACTED` + `commit`, для обоих режимов reliability | Постановка `REQ-93-1` и ADR-0008 о персистентном случае | `openspec/changes/93-follow-up-14-plan/specs/jakarta-message-contract/spec.md:13-14`; `arch/0008-header-and-cached-bytes-invariant.md:61-64`; `tests/DisableHeadersTest.cpp:98-136` |
| Как проверить повторное включение | На одном `Producer` внутри каждого режима перебрать четыре сочетания, включая возврат каждой подсказки из отключённой в включённую | Постановка `REQ-93-1` | `openspec/changes/93-follow-up-14-plan/specs/jakarta-message-contract/spec.md:13-14`; `tests/DisableHeadersTest.cpp:95-111` |

## 6. Цена отката

- **Откатывается:** изолированное дополнение `tests/DisableHeadersTest.cpp:89-137` и материалы
  задачи; принятые `REQ-70-1` и ADR-0008 сохраняются —
  `openspec/changes/93-follow-up-14-plan/design.md:30-31`.
- **Уже необратимо:** нет: формат данных, публичный API, wire-команды и внешние эффекты не
  менялись — `handoffs/current/93/runtime-output/docwriter/result.json:5,16`;
  `openspec/changes/93-follow-up-14-plan/design.md:4`.
- **Класс обратимости:** обратимое изменение.

## 7. Демонстрация

Не применяется: слот `DEMO_CMD` равен `— (сетевого брокера нет)` (`PROJECT.md:81`), а изменение
не меняет продуктовый сценарий; проверка выполняется локальным C++ test runner —
`handoffs/current/93/runtime-output/reviewer/criterion.log:11-17`.
