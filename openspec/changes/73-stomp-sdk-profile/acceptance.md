# Объяснение изменения — 73 Профиль STOMP для клиентских библиотек

> **Это вход человеческого решения** (AEF, Стандарт 4), а не подтверждение корректности.
> Здесь нет вердикта о корректности: записи проверок приведены как источники, а решение о
> приёмке, архивировании и слиянии остаётся за человеком. Каждое утверждение несёт ссылку.
>
> Класс документа до приёмки — рабочий вход решения; после приёмки — K4.

- **Спецификация-источник:** `openspec/specs/jakarta-broker-transport/spec.md:9-36` (`REQ-73-2`)
- **Адресат решения:** Owner — Александр Бычук
  (`openspec/changes/73-stomp-sdk-profile/proposal.md:4`)
- **Дельта:** `openspec/changes/73-stomp-sdk-profile/specs/jakarta-broker-transport/spec.md:1-116`
  (`REQ-73-2`; добавлен сценарий `SdkPublishedVectors`)
- **Проект и границы:** `openspec/changes/73-stomp-sdk-profile/proposal.md:7-23`,
  `openspec/changes/73-stomp-sdk-profile/design.md:1-105`,
  `openspec/changes/73-stomp-sdk-profile/tasks.md:3-17`
- **Отчёты стадий и шлюзов:**
  `handoffs/current/73/runtime-output/reviewer/result.json:2-12`,
  `handoffs/current/73/runtime-output/nfr/result.json:2-10`,
  `handoffs/current/73/runtime-output/conformance/result.json:2-13`,
  `handoffs/current/73/runtime-output/security/result.json:2-12`,
  `handoffs/current/73/runtime-output/docwriter/result.json:2-15`;
  полные прогоны и контрольные записи — в разделе 4
- **Составлено:** `claude-deepseek-flash`, 2026-12-28 — стадия объяснения, независима от
  агента-автора

## 1. Что изменится в поведении

**Для пользователя брокера в наблюдаемом поведении продукта — ничего.** Изменение
`test_only`: в диффе нет продуктовых исходников `server/`, `clients/`, `src/` или `include/`;
меняются только документы изменения, `tests/WireContractTest.cpp` и новый
`tests/fixtures/stomp-operations-v1.tsv`
(`handoffs/current/73/runtime-output/security/evidence/scope-diff.txt:1-20`;
`openspec/changes/73-stomp-sdk-profile/proposal.md:14`;
`openspec/changes/73-stomp-sdk-profile/design.md:6`).

**Для автора будущего SDK или независимого клиента меняется проверяемая поверхность:**
в репозитории появляется языконезависимый набор векторов и тест, который воспроизводит его
через существующий loopback peer
(`openspec/changes/73-stomp-sdk-profile/proposal.md:8,11`;
`openspec/changes/73-stomp-sdk-profile/design.md:60-80`).

| Что увидят иначе | Было | Стало | Источник |
|---|---|---|---|
| Публичные векторы operations-v1 | В спецификации-факте 12 сценариев `REQ-73-2`; отдельного TSV с общими входами и ожиданиями в наборе не было | Добавлены `tests/fixtures/stomp-operations-v1.tsv` (13 записей, 7 колонок) и `WireContractTest.SdkPublishedVectors` | `openspec/specs/jakarta-broker-transport/spec.md:37-114`; `openspec/changes/73-stomp-sdk-profile/specs/jakarta-broker-transport/spec.md:112-115`; `tests/fixtures/stomp-operations-v1.tsv:1-15` |
| Воспроизведение без C++ SDK | Ожидания были распределены по C++-проверкам; готового табличного файла для внешнего клиента не было | Файл читается стандартной библиотекой (`fopen`, `from_chars`), без новой зависимости; `request_hex` задаёт полный входной кадр, `expected_body_hex` — точные байты TMQ1, `-` означает отсутствие применимого значения | `openspec/changes/73-stomp-sdk-profile/design.md:60-63`; `tests/WireContractTest.cpp:3466-3529`; `tests/fixtures/stomp-operations-v1.tsv:1-15` |
| Состав проверки | Отдельного сценария на сквозное чтение TSV не было | Проверяются положительные и отрицательные кадры согласования, отказ `plain` SEND/SUBSCRIBE, затем на одном соединении `start`, `unsupported`, `session`, `truncated`, `stop`; фрагментация, склейка с heartbeat, внутренний NUL TMQ1 и повреждённый TSV | `openspec/changes/73-stomp-sdk-profile/specs/jakarta-broker-transport/spec.md:112-115`; `openspec/changes/73-stomp-sdk-profile/design.md:65-80`; `tests/WireContractTest.cpp:3495-3586`; `handoffs/current/73/runtime-output/conformance/fixture_check.log:1-24` |

```mermaid
flowchart LR
    F["NEW: tests/fixtures/stomp-operations-v1.tsv<br/>13 строк, 7 колонок"] --> T["NEW: WireContractTest.SdkPublishedVectors"]
    T --> P["Существующий OperationsPeer<br/>и loopback BrokerServer"]
    P --> C["Без изменений:<br/>STOMP 1.2 / operations-v1 / TMQ1"]
    classDef new fill:#e8f5e9,stroke:#2e7d32;
    class F,T new;
```

**Что НЕ изменилось, хотя можно было ожидать:**

- Продуктовые API, wire-команды и поля, настройки тайм-аута, потоки callbacks, гарантии
  повторного выполнения, серверная push-доставка, кредитный контур, Protobuf и реализация SDK —
  `openspec/changes/73-stomp-sdk-profile/proposal.md:14`;
  `openspec/changes/73-stomp-sdk-profile/design.md:6-8`.
- `WireConnection`, STOMP 1.2, профиль `operations-v1` и конверт `TMQ1` сохранены; действует
  один служебный `SUBSCRIBE`, команды идут служебным `SEND`, исход приходит отдельным
  служебным `MESSAGE` (`openspec/changes/73-stomp-sdk-profile/design.md:6,29-30`;
  `arch/0011-stomp-operations-profile.md:18-30`). План Protobuf в ADR-0001 также сохранён
  (`arch/0001-wire-protocol-protobuf.md:21-34`).
- Все 12 существующих сценариев `REQ-73-2` сохранены; новым является 13-й сценарий
  `SdkPublishedVectors`
  (`handoffs/current/73/runtime-output/docwriter/documentation-review.md:17-18`;
  `handoffs/current/73/runtime-output/docwriter/documentation-check.log:2-3`).
- Неизвестное имя операции в закрытом множестве `operations-v1` по-прежнему даёт
  коррелированный `invalid-argument`, а не новый код `unsupported`
  (`openspec/changes/73-stomp-sdk-profile/design.md:49`;
  `tests/fixtures/stomp-operations-v1.tsv:12`;
  `tests/WireContractTest.cpp:3558-3561`).

**Границы утверждения.** 13 векторов не проверяют реализацию SDK, thread-affinity,
обработку callbacks или серверную push-доставку; точный порядок `RECEIPT`/доставки/итога,
отсутствие слепого повтора при `unknown` и сохранность данных остаются за сохранёнными
сценариями `REQ-73-2` (`openspec/changes/73-stomp-sdk-profile/design.md:8,51-53,80`;
`openspec/changes/73-stomp-sdk-profile/tasks.md:25`).

## 2. Что изменилось в устройстве

Не применимо: границы продукта, `WireConnection`, ADR-0001/0002/0011, wire-команды,
формат хранения и зависимости не менялись. Дифф ограничен постановкой изменения, одним
тестовым файлом и новым TSV
(`handoffs/current/73/runtime-output/security/evidence/scope-diff.txt:1-20`;
`openspec/changes/73-stomp-sdk-profile/design.md:6,29-30`;
`handoffs/current/73/runtime-output/reviewer/result.json:5`).

## 3. Изменённый сценарий проверки

Продуктовый жизненный цикл и порядок протокола не менялись. Ниже — новый проверочный
сценарий `SdkPublishedVectors`, который использует существующие `OperationsFixture`,
`OperationsPeer` и loopback `BrokerServer`
(`tests/WireContractTest.cpp:2086-2092,3464-3591`;
`openspec/changes/73-stomp-sdk-profile/design.md:65-80`;
`openspec/changes/73-stomp-sdk-profile/proposal.md:14`).

```mermaid
sequenceDiagram
    participant T as WireContractTest.SdkPublishedVectors
    participant F as stomp-operations-v1.tsv
    participant B as BrokerServer (loopback)
    participant P as OperationsPeer

    T->>F: прочитать 13 строк (не более 65536 байт, конечный LF)
    Note over T,P: NEW: тест и TSV; брокер и OperationsPeer уже существовали
    loop 6 строк negotiate
        T->>B: новое TCP; request_hex двумя половинами
        B-->>T: CONNECTED или ERROR
    end
    loop 2 строки plain
        T->>B: новое TCP; обычный CONNECT без capability
        B-->>T: CONNECTED
        T->>B: SEND или SUBSCRIBE двумя половинами
        B-->>T: ERROR unsupported-command и EOF
    end
    T->>B: одно TCP: CONNECT framing-v1,operations-v1
    B-->>T: CONNECTED
    T->>B: SUBSCRIBE /_tinymq/operations-v1/results с receipt
    B-->>T: RECEIPT
    loop start, unsupported, session, truncated, stop
        T->>B: SEND (start: плюс LF heartbeat; остальные — двумя половинами)
        B-->>T: RECEIPT
        B-->>T: MESSAGE (x-tinymq-result и тело TMQ1)
    end
```

1. Тест читает файл целиком, требует конечный LF, семь непустых колонок, точный перечень
   из 13 уникальных `id` и завершающий NUL в каждом `request_hex`; ошибка формата приводит к
   отказу проверки, а не к пропуску строки
   (`tests/WireContractTest.cpp:3466-3529`;
   `openspec/changes/73-stomp-sdk-profile/design.md:63,65-67`).
2. Первые восемь строк — шесть `negotiate` и две `plain`. `negotiate` открывает свежее TCP
   без предварительного `CONNECT`, делит кадр пополам и проверяет `CONNECTED`/`ERROR`,
   `message`, `x-tinymq-capabilities`, пустое тело, а для `CONNECTED` — `version:1.2` и
   `heart-beat:0,0`; после `ERROR` ожидает EOF. `plain` сначала выполняет обычный `CONNECT`,
   затем `SEND` или `SUBSCRIBE` и ожидает `ERROR unsupported-command` с EOF
   (`tests/WireContractTest.cpp:3530-3556`;
   `openspec/changes/73-stomp-sdk-profile/design.md:68-70`;
   `tests/fixtures/stomp-operations-v1.tsv:3-10`).
3. Последние пять строк выполняются на одном TCP после согласования
   `framing-v1,operations-v1` и служебной подписки. Для каждой строки проверяется пара
   `RECEIPT` и терминальный `MESSAGE`: `receipt-id` и `x-tinymq-command-id` совпадают с `id`
   строки, `x-tinymq-result` равен `expected_detail`, `content-length` соответствует телу,
   `message-id` уникален, стандартный `ack` и `x-tinymq-ack` отсутствуют, тело побайтно равно
   `expected_body_hex` (`544d51310000` для пустой записи `TMQ1`). `x-tinymq-session` непуст
   только у успешной строки `session` и не сравнивается с фиксированным числом
   (`tests/WireContractTest.cpp:1910-1913,1943-1961,3558-3586`;
   `openspec/changes/73-stomp-sdk-profile/design.md:72-78`;
   `tests/fixtures/stomp-operations-v1.tsv:11-15`).
4. Для строки `start` (`glued`) первый октет записывается отдельно, затем остаток кадра и один
   LF после завершающего NUL; к остальным строкам heartbeat не добавляется. Это проверка
   склейки, а не обещание одновременного допуска двух команд
   (`tests/WireContractTest.cpp:3563-3570`;
   `openspec/changes/73-stomp-sdk-profile/design.md:76,80`).

## 4. Связь с намерением

| Требование | Чем закрыто | Чем подтверждено |
|---|---|---|
| `REQ-73-2` — публичные языконезависимые векторы `operations-v1` | Сценарий `SdkPublishedVectors` в дельте; `tests/fixtures/stomp-operations-v1.tsv`; `WireContractTest.SdkPublishedVectors` (`openspec/changes/73-stomp-sdk-profile/specs/jakarta-broker-transport/spec.md:112-115`; `tests/WireContractTest.cpp:3464-3591`) | В контрольных записях полный набор содержит 207 тестов и завершён с `207/207`, включая `WireContractTest.SdkPublishedVectors` (`handoffs/current/73/runtime-output/check-f8169e7ed28f423d9295380f9d6c89fa.json`; `handoffs/current/73/runtime-output/check-adc3a9e213d84a229e8adff4a817ed74.json`; `handoffs/current/73/runtime-output/check-553dd7c0839e41278c267fb8fb397ebb.json`) |
| `REQ-73-2` — сохранённые сценарии и семантика `RECEIPT`/доставки/исхода | 12 существующих сценариев сохранены в дельте; сохранённые тесты `OperationsCapability`, `OperationsEncoding`, `SessionAndReceiptIsolation`, `NetworkOperationMatrix`, `CommitReplyLost`, `SendAndAckReplyLost` не заменяются новым TSV | `handoffs/current/73/runtime-output/docwriter/documentation-review.md:17-25`; `handoffs/current/73/runtime-output/conformance/scenario_coverage_check.log:1-24`; `openspec/changes/73-stomp-sdk-profile/tasks.md:25` |
| `ADR-0011` — один служебный `SUBSCRIBE`, команды через `SEND`, отдельный терминальный `MESSAGE`, `TMQ1` | Дизайн сохраняет принятую архитектуру; тест проверяет `RECEIPT` и терминальный `MESSAGE` с `x-tinymq-result` и телом `TMQ1` | `arch/0011-stomp-operations-profile.md:18-30`; `openspec/changes/73-stomp-sdk-profile/design.md:29-30`; `tests/WireContractTest.cpp:1943-1961,3571-3586` |
| `REQ-73-9` — общая семантика SDK остаётся в отдельном срезе | В этом изменении нет публичных SDK API, callbacks, настроек тайм-аута или гарантий повторного выполнения; реализация SDK не заявляется | `openspec/changes/73-stomp-sdk-profile/design.md:8`; `openspec/changes/73-stomp-sdk-profile/proposal.md:14` |

Расхождений между формулировкой дельты и добавленными векторами в проверенных источниках не
заявлено: `DocWriter` зафиксировал 13 сценариев и соответствие TSV `design.md`
(`handoffs/current/73/runtime-output/docwriter/documentation-review.md:14-29`). При этом
отдельный открытый вопрос по документации отмечен в разделе 5.

Наблюдаемые результаты переданных прогонов (ниже — записи стадий и контрольных проверок, а не
вердикт объяснения):

- **Producer:** `technical_verdict: paused`, `wait_reason: environment`; `target_files` пуст,
  статическая проверка TSV прошла, а сборки и loopback-проверки переданы доверенному
  контроллеру
  (`handoffs/current/73/runtime-output/producer/result.json:2-11`;
  `handoffs/current/73/runtime-output/producer/static-check.log:3`).
- **Reviewer:** `technical_verdict: approved`, `questions: []`; собственные не-сетевые
  проверки — `trace tests` 0 ошибок, TSV 13 строк / 0 ошибок, preflight
  `AEF_GENERIC_FIXTURE_SOURCE_PASSED`
  (`handoffs/current/73/runtime-output/reviewer/result.json:2-12`;
  `handoffs/current/73/runtime-output/reviewer/trace-tests.log:1`;
  `handoffs/current/73/runtime-output/reviewer/fixture-check.log:1-3`;
  `handoffs/current/73/runtime-output/reviewer/preflight.log:1`). В двух контрольных
  прогонах Reviewer собраны Debug, `tiny_mq_test_clang_tidy` и Release, полный набор —
  207/207; `WireContractTest.SdkPublishedVectors` — `OK`
  (`handoffs/current/73/runtime-output/check-f8169e7ed28f423d9295380f9d6c89fa.json`;
  `handoffs/current/73/runtime-output/check-adc3a9e213d84a229e8adff4a817ed74.json`).
- **НФТ:** первый замер `mini-pc-2` записан как `technical_verdict: unobserved` у
  контроллера, его сводка имеет `verdict: rejected`, а серия
  `Topic_AutoAck_NonPersistent_RoundTrip` помечена `noisy`
  (`handoffs/current/73/runtime-output/mini-pc-2/retained/verification.json:99-113,363`;
  `handoffs/current/73/runtime-output/mini-pc-2/received/summary.json:2,44-81`). В
  независимом замере `mini-pc-3` — `technical_verdict: passed`, 15 горячих путей и два
  `WireOperationsProfile` в статусе `pass`, максимальная дельта CPU/op `+0,7825%`,
  максимальный CPU CV `2,81%`, 70 файлов манифеста без расхождений
  (`handoffs/current/73/runtime-output/nfr/logs/nfr-recompute.log:1-31`;
  `handoffs/current/73/runtime-output/mini-pc-3/retained/verification.json:219-234,315-355`).
  Итоговый пакет НФТ — `passed`
  (`handoffs/current/73/runtime-output/nfr/result.json:2-10`).
- **Conformance:** `technical_verdict: passed`; 13 сценариев сопоставлены, отрицательные
  пробы фикстуры отклоняются, дрейфа `Entity inventory` нет
  (`handoffs/current/73/runtime-output/conformance/result.json:2-13`;
  `handoffs/current/73/runtime-output/conformance/scenario_coverage_check.log:1-24`;
  `handoffs/current/73/runtime-output/conformance/fixture_check.log:1-24`). В контрольном
  Debug-прогоне — 207/207
  (`handoffs/current/73/runtime-output/check-553dd7c0839e41278c267fb8fb397ebb.json`).
- **Security:** роль зафиксировала `technical_verdict: not_applicable`: продуктовые исходники
  не затронуты, security surface не меняется
  (`handoffs/current/73/runtime-output/security/result.json:2-12`;
  `handoffs/current/73/runtime-output/security/evidence/scope-diff.txt:1-20`;
  `handoffs/current/73/runtime-output/security/evidence/fixture-check.txt:1-8`). В переданной
  контрольной записи ASan-прогон завершён с `exit 0` (целевой и отфильтрованный наборы);
  это наблюдение контроллера, а не вердикт роли
  (`handoffs/current/73/runtime-output/check-207df369dd6147389c62cf1d469b7cb7.json`).
- **DocWriter:** `technical_verdict: passed`, `status: documented`, `product_delta: null`;
  `openspec.py validate` — 0 ошибок, два предупреждения относятся к другим спецификациям-фактам
  (`handoffs/current/73/runtime-output/docwriter/result.json:2-15`;
  `handoffs/current/73/runtime-output/docwriter/openspec-validate.log:1-5`). Отмечено, что
  `docs/client-guide.md` пока не ссылается на новый TSV, а фрагмент для вставки подготовлен
  в `handoffs/current/73/runtime-output/docwriter/client-guide-operations-v1-vectors.md`
  (`handoffs/current/73/runtime-output/docwriter/documentation-review.md:30-45`).

## 5. Точки решения

| Развилка | Что выбрано | Кто решил или что зафиксировало | Источник |
|---|---|---|---|
| Проверять принятое поведение или менять продукт? | Только `test_only`: добавить векторы и тест, не трогая продукт, API, wire-поля и `WireConnection`; новых решений Owner в пакете не записано | Ограничения постановки (`tasks.md`, `proposal.md`) | `openspec/changes/73-stomp-sdk-profile/proposal.md:14`; `openspec/changes/73-stomp-sdk-profile/tasks.md:13-17,32-35`; `handoffs/current/73/runtime-output/security/evidence/scope-diff.txt:1-20` |
| Как подтверждать `cpp`-сборки и loopback, если модельная среда их не допускает? | Producer остановлен с `paused` по `environment`; диагностический прогон не объявлен PASS, исполнение передано доверенному контроллеру | Producer и контроллер | `handoffs/current/73/runtime-output/producer/result.json:2-11`; `handoffs/current/73/runtime-output/check-f8169e7ed28f423d9295380f9d6c89fa.json`; `handoffs/current/73/runtime-output/check-adc3a9e213d84a229e8adff4a817ed74.json`; `handoffs/current/73/runtime-output/check-553dd7c0839e41278c267fb8fb397ebb.json` |
| Первый НФТ-замер дал `noisy`/`unobserved`, второй — `passed`. Какой результат оставить? | Сохранены оба наблюдения; итоговый НФТ-пакет опирается на `mini-pc-3` (`passed`, максимум `+0,7825%`, CV `2,81%`), первый остаётся в `mini-pc-2` с шумной серией `Topic_AutoAck_NonPersistent_RoundTrip` | НФТ-шлюз и контроллер | `handoffs/current/73/runtime-output/mini-pc-2/retained/verification.json:99-113,363`; `handoffs/current/73/runtime-output/mini-pc-2/received/summary.json:2,44-81`; `handoffs/current/73/runtime-output/nfr/logs/nfr-recompute.log:5-31`; `handoffs/current/73/runtime-output/nfr/result.json:2-10` |
| Почему `start` в векторе ожидает `ok`, хотя `CONNECTED` уже получен? | `CONNECTED` завершает только транспортное согласование; служебная подписка не вызывает `start`, а `CONNECTION_START` разрешён для открытого соединения и допускает повтор | Принятый lifecycle и `design.md` (без нового решения) | `openspec/changes/73-stomp-sdk-profile/design.md:58`; `openspec/specs/connection/spec.md:22-24`; `server/src/transport/StompConnection.cpp:586-590,799-801,826-837`; `server/src/session/Connection.h:75`; `server/src/session/Connection.cpp:39-49` |
| Включать ли ссылку на TSV в руководство клиента в этом же изменении? | В кандидате TSV уже лежит в `tests/fixtures/`, но `docs/client-guide.md` его пока не упоминает; DocWriter подготовил фрагмент `client-guide-operations-v1-vectors.md` и указывает, что он должен быть включён в тот же MR. Окончательный выбор остаётся человеку | DocWriter и оркестратор; решение — за `Owner` | `handoffs/current/73/runtime-output/docwriter/result.json:6`; `handoffs/current/73/runtime-output/docwriter/documentation-review.md:30-45`; `handoffs/current/73/runtime-output/docwriter/client-guide-operations-v1-vectors.md:1-65`; `docs/client-guide.md:203-221` |

## 6. Цена отката

- **Откатывается:** новые тесты и векторы — убрать `WireContractTest.SdkPublishedVectors` и
  `tests/fixtures/stomp-operations-v1.tsv`; принятые требования, транспорт и исторические
  свидетельства сохраняются, архивный пакет не переписывается
  (`openspec/changes/73-stomp-sdk-profile/design.md:90-91`).
- **Уже необратимо:** нет — продуктовые исходники, формат данных, публичный API, wire-поля и
  внешние эффекты не менялись; TSV является тестовыми данными, а не wire-полями
  (`openspec/changes/73-stomp-sdk-profile/design.md:61`;
  `openspec/changes/73-stomp-sdk-profile/proposal.md:14`;
  `handoffs/current/73/runtime-output/security/evidence/scope-diff.txt:1-20`).
- **Класс обратимости** (Стандарт 21): **обратимое** — откат ограничен тестом и векторами
  (`openspec/changes/73-stomp-sdk-profile/design.md:90-91`).

## 7. Демонстрация

Отдельного сетевого CLI и пользовательского сценария «до и после» нет: `DEMO_CMD` —
`— (сетевого брокера нет)` (`PROJECT.md:81`), а `BrokerServer::startLoopback()` вызывается
встраивающим приложением (`docs/client-guide.md:142-143`). Продуктовое поведение не
менялось, поэтому ниже — воспроизводимый запуск новой проверки, а не пользовательское
свидетельство поведения. Тест сам поднимает loopback `BrokerServer` и использует существующий
`OperationsPeer` (`tests/WireContractTest.cpp:2086-2092`;
`openspec/changes/73-stomp-sdk-profile/proposal.md:14`;
`openspec/changes/73-stomp-sdk-profile/design.md:6`).

```sh
# До: на закреплённой базе (см. tasks.md:25) нет ни TSV, ни SdkPublishedVectors.
git show 12f7994a9c44fceb9ee6627197b877fc4cca25e3:tests/WireContractTest.cpp | rg -n 'SdkPublishedVectors'
git cat-file -e 12f7994a9c44fceb9ee6627197b877fc4cca25e3:tests/fixtures/stomp-operations-v1.tsv 2>/dev/null || echo "TSV отсутствует"
# Ожидается: пустой вывод поиска и строка "TSV отсутствует".

# После: собрать проверочную конфигурацию и запустить защищённый критерий.
export VCPKG_ROOT=<подготовленный vcpkg 2026.06.24>
cmake --preset debug -DENABLE_TESTS=ON
cmake --build --preset debug --parallel
./cmake-build-debug/tiny_mq --gtest_filter='WireContractTest.SdkPublishedVectors'
# Ожидается: [ RUN      ] WireContractTest.SdkPublishedVectors
#            [       OK ] WireContractTest.SdkPublishedVectors
#            [  PASSED  ] 1 test.
```

Команды соответствуют проектному контракту (`PROJECT.md:117-121`) и фрагменту DocWriter
(`handoffs/current/73/runtime-output/docwriter/client-guide-operations-v1-vectors.md:60-65`).
Зафиксированный в контрольной записи полный прогон — 207/207, включая
`WireContractTest.SdkPublishedVectors`
(`handoffs/current/73/runtime-output/check-f8169e7ed28f423d9295380f9d6c89fa.json`;
`handoffs/current/73/runtime-output/check-adc3a9e213d84a229e8adff4a817ed74.json`;
`handoffs/current/73/runtime-output/check-553dd7c0839e41278c267fb8fb397ebb.json`).
