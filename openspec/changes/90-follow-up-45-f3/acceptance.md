# Объяснение изменения — 90 Покрытие приоритетов при восстановлении durable-подписки

> **Это вход человеческого решения** (AEF, Стандарт 4), а не подтверждение корректности.
> Проверки описаны по их записям; вывод о приёмке остаётся за человеком.
>
> Класс документа: **K4 — историческое знание** после приёмки; до приёмки — рабочий вход решения.

- **Спецификация-дельта:** `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:5`
- **Адресат решения:** Owner Александр Бычук — `openspec/changes/90-follow-up-45-f3/proposal.md:2`
- **Требование и сценарий:** `REQ-90-1` — `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:8`;
  `FollowUp45_f3` — `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:11`
- **Записи проверок:** `handoffs/current/90/runtime-output/reviewer/result.json:2`,
  `handoffs/current/90/runtime-output/conformance/result.json:2`,
  `handoffs/current/90/runtime-output/security/result.json:6`,
  `handoffs/current/90/runtime-output/nfr/result.json:2`
- **Составлено:** `claude-deepseek-flash`, 2026-12-27 — стадия объяснения, независима от автора теста

## Состояние свидетельств перед решением

Ниже перечислены факты из имеющихся записей, а не вывод этого объяснения:

- Reviewer: защищённый критерий `DurableSubscriberTest.FollowUp45_f3` прошёл; `DurableSubscriberTest` и
  `PriorityOrderingTest` — 14/14, `trace sdd` и `trace tests` — 0 ошибок
  (`handoffs/current/90/runtime-output/reviewer/criterion.log`,
  `handoffs/current/90/runtime-output/reviewer/suite.log`,
  `handoffs/current/90/runtime-output/reviewer/trace-sdd.log`,
  `handoffs/current/90/runtime-output/reviewer/trace-tests.log`).
- Conformance: тот же защищённый критерий прошёл; фокусные наборы — 14/14
  (`handoffs/current/90/runtime-output/conformance/criterion.log`,
  `handoffs/current/90/runtime-output/conformance/suite.log`).
- Security: область не применима к test-only изменению; ASan-прогон `DurableSubscriberTest.*` — 9/9
  (`handoffs/current/90/runtime-output/security/result.json:6`,
  `handoffs/current/90/runtime-output/security/asan-DurableSubscriberTest.log`).
- NFR: контроллер передал итоговый технический результат `passed`; итоговый замер завершился с кодом 0,
  в нём нет findings, максимальная CPU-дельта — 1,1854% (`handoffs/current/90/runtime-output/mini-pc-3/stdout.json`,
  `handoffs/current/90/runtime-output/mini-pc-3/retained/verification.json`,
  `handoffs/current/90/runtime-output/nfr/result.json:2`). Предыдущий замер был `noisy` и не считается
  подтверждением (`handoffs/current/90/runtime-output/mini-pc-2/retained/verification.json`).
- OpenSpec validation: 0 ошибок и 2 предупреждения в несвязанных спецификациях-фактах
  (`handoffs/current/90/runtime-output/docwriter/logs/openspec-validate.log`).

## 1. Что изменится в поведении

Поведение продукта не меняется. Изменение делает уже принятое поведение durable replay явно проверяемым:
после полного пересоздания `Exchange` persistent backlog должен вернуться в порядке убывания приоритета,
а внутри одной полосы — в порядке отправки; лишних или повторных сообщений быть не должно
(`REQ-90-1`, `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:13`,
`openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:14`).

| Что увидят иначе | Было | Стало | Источник |
|---|---|---|---|
| Регрессия порядка сообщений после восстановления durable-подписки | В `review 45` путь durable replay был отмечен как не покрытый отдельным priority-тестом; предлагалось завести его в `DurableSubscriberTest.cpp` | В наборе появился `DurableSubscriberTest.FollowUp45_f3`; он готовит backlog из шести persistent-сообщений с приоритетами `2, 9, 5, 9, 2, 5`, пересоздаёт `Exchange` на том же каталоге и требует получения `9, 9, 5, 5, 2, 2` с точным содержимым и приоритетами, затем пустого чтения | `docs/reviews/45-priority-ordering.review.md:886`; `docs/reviews/45-priority-ordering.review.md:943`; `REQ-90-1` — `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:5`; `tests/DurableSubscriberTest.cpp:355` |
| Публичный C++ API, сетевой протокол, формат хранения и поведение стандартных durable-подписок | Не меняются | Не меняются: дифф затрагивает только `tests/DurableSubscriberTest.cpp` и документы `openspec/changes/90-follow-up-45-f3/`; реализация, API и архитектура не требовали изменений | `openspec/changes/90-follow-up-45-f3/proposal.md:12`; `openspec/changes/90-follow-up-45-f3/design.md:4`; `openspec/changes/90-follow-up-45-f3/design.md:61` |

**Что не изменилось, хотя можно было ожидать:** если тест обнаружит несоответствие, это не разрешает
исправлять продукт в рамках данного test-only изменения; несоответствие требует отдельного рассмотрения
(`openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:14`).

## 2. Что изменилось в устройстве

Не применимо: границы, публичный API, формат хранения и положения ADR-0009 не менялись
(`openspec/changes/90-follow-up-45-f3/design.md:4`,
`arch/0009-destination-claim-and-ownership.md:12`,
`arch/0009-destination-claim-and-ownership.md:14`). Поэтому отдельной архитектурной схемы «было → стало» нет.

## 3. Добавленный проверяемый сценарий

Сценарий ниже нов только как исполняемый тест. Продуктовый жизненный цикл остаётся прежним: восстановление
читает записи хранилища и помещает сообщения в уже существующие полосы `DeliveryState`
(`openspec/changes/90-follow-up-45-f3/design.md:4`,
`server/src/routing/Destination.cpp:465`,
`server/src/routing/Destination.cpp:567`).

```mermaid
sequenceDiagram
    participant T as FollowUp45_f3 [новый тест]
    participant A as Exchange #1 [существующий продукт]
    participant S as Хранилище на диске [существующий продукт]
    participant B as Exchange #2 [существующий продукт]

    T->>A: createDurableConsumer(clientId, subName)
    Note over A: legacy durable-подписка создана; её consumer отключается
    T->>A: send 6 PERSISTENT, priority 2,9,5,9,2,5
    A->>S: сохранить persistent backlog
    T->>A: закрыть Exchange #1
    T->>B: создать Exchange #2 на том же каталоге
    T->>B: reopen durable subscription с той же идентичностью
    B->>S: scan()
    S-->>B: записи по позиции хранения
    B->>B: replay() → retry() → полосы priority
    B-->>T: recv(): 9,9,5,5,2,2, затем пусто
```

Внутри `DeliveryState` сообщение попадает в полосу своего приоритета, а выборка берёт старшую непустую
полосу и её первый элемент (`server/src/routing/Destination.cpp:57`,
`server/src/routing/Destination.cpp:92`). Поэтому отправленный порядок `low-first, high-first, middle-first,
high-second, low-second, middle-second` превращается в ожидаемый порядок чтения `high-first, high-second,
middle-first, middle-second, low-first, low-second`
(`tests/DurableSubscriberTest.cpp:358`,
`tests/DurableSubscriberTest.cpp:362`,
`tests/DurableSubscriberTest.cpp:363`,
`tests/DurableSubscriberTest.cpp:405`).

```mermaid
flowchart LR
    subgraph NEW["Новое: только тест"]
      T["FollowUp45_f3<br/>6 persistent сообщений"]
    end
    subgraph EXISTING["Существующий путь продукта"]
      S["Записи хранилища<br/>2, 9, 5, 9, 2, 5"]
      R["replay() по позиции хранения"]
      D["DeliveryState<br/>полосы priority"]
      O["recv()<br/>9, 9, 5, 5, 2, 2"]
    end
    T --> S --> R --> D --> O
```

Проверка явно пересоздаёт `Exchange` с тем же `CurrentTestSuiteStorageDir`, а не только переподключает
consumer к состоянию в памяти (`tests/DurableSubscriberTest.cpp:393`,
`tests/DurableSubscriberTest.cpp:394`). Это соответствует условию сценария
(`openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:13`).

## 4. Связь с намерением

| Требование спецификации | Чем закрыто | Чем подтверждено |
|---|---|---|
| `REQ-90-1` — покрытие приоритетов при восстановлении durable-подписки | `tests/DurableSubscriberTest.cpp:355`; сценарий и критерии — `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:13`, `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:14` | `DurableSubscriberTest.FollowUp45_f3`; записи прогонов — `docs/reviews/45-priority-ordering.review.md:886`, `handoffs/current/90/runtime-output/reviewer/criterion.log`, `handoffs/current/90/runtime-output/conformance/criterion.log` |

Есть расхождение формулировок в самой постановке: `Outcome` и `Expected effect` всё ещё говорят
«Durable subscriber replay path не покрыт priority-тестом info ОСТАЁТСЯ»
(`openspec/changes/90-follow-up-45-f3/proposal.md:9`,
`openspec/changes/90-follow-up-45-f3/proposal.md:21`), тогда как дельта добавляет `REQ-90-1`,
её сценарий и ссылку на тест
(`openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:5`,
`openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:11`,
`openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:15`). Эта фраза устарела
относительно результата и не меняет смысл сценария, но её стоит устранить до приёмки либо отдельно
зафиксировать, что она не является частью решения.

## 5. Точки решения

| Развилка | Что выбрано | Кто решил | Источник |
|---|---|---|---|
| Исправлять пробел внутри исходной спеки 45 или завести отдельную задачу | Заведено отдельное test-only изменение `90-follow-up-45-f3` с критерием `DurableSubscriberTest.FollowUp45_f3` | Источник review 45 и постановка `REQ-90-1` | `docs/reviews/45-priority-ordering.review.md:943`; `openspec/changes/90-follow-up-45-f3/proposal.md:6`; `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:5` |
| Как задать разные приоритеты через существующий legacy API, не меняя API и не используя неочевидные producer defaults | Перед обычным `producer->send(message)` тест записывает `message.jmsHeaders.priority`; без `setDefault` существующий `Producer::send` сохраняет приоритет сообщения | Analyst по закреплённой реализации API; классификация `agreed_decision` | `tests/DurableSubscriberTest.cpp:384`; `tests/DurableSubscriberTest.cpp:386`; `tests/DurableSubscriberTest.cpp:389`; `server/src/session/Producer.h:44`; `server/src/session/Producer.cpp:56`; `server/src/session/Producer.cpp:104`; `handoffs/current/90/runtime-output/analyst/result.json:4` |
| Проверять только переподключение к состоянию в памяти или полное восстановление с диска | Выбрано полное пересоздание `Exchange` с тем же каталогом хранения | Сценарий `REQ-90-1` | `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:13`; `tests/DurableSubscriberTest.cpp:393` |
| Что делать, если исходное поведение не подтвердится тестом | Тест обязан проходить на исходной реализации; исправлять продукт в этом изменении запрещено, несоответствие выносится отдельно | Ограничение постановки `REQ-90-1` | `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:14`; `openspec/changes/90-follow-up-45-f3/tasks.md:7` |
| Устаревшая фраза `ОСТАЁТСЯ` в `Outcome`/`Expected effect` | Стадией объяснения не исправлялась; вынесена на решение Owner как расхождение постановки | Owner — решение остаётся открытым | `openspec/changes/90-follow-up-45-f3/proposal.md:9`; `openspec/changes/90-follow-up-45-f3/proposal.md:21`; `openspec/changes/90-follow-up-45-f3/specs/jakarta-destinations/spec.md:5` |

Ранняя остановка Producer с `wait_reason: environment` относилась к отсутствию готовых build-каталогов,
а не к развилке о содержании изменения; проверки были переданы контроллеру
(`handoffs/current/90/runtime-output/producer/result.json:2`,
`handoffs/current/90/runtime-output/producer/result.json:3`).

## 6. Цена отката

- **Откатывается:** удаление добавленного `DurableSubscriberTest.FollowUp45_f3` и test-only дельты
  `openspec/changes/90-follow-up-45-f3/`; продуктовый код, API и хранилище откатывать не требуется
  (`tests/DurableSubscriberTest.cpp:355`,
  `openspec/changes/90-follow-up-45-f3/design.md:4`,
  `openspec/changes/90-follow-up-45-f3/design.md:11`).
- **Уже необратимо:** нет. Тест использует изолированный каталог тестового набора, который удаляется в
  `SetUp`/`TearDown`; миграций формата, публичных контрактов или внешних эффектов нет
  (`tests/DurableSubscriberTest.cpp:17`,
  `tests/DurableSubscriberTest.cpp:21`,
  `tests/TestHelper.h:15`).
- **Класс обратимости** (Стандарт 21): **обратимое** test-only изменение.

## 7. Демонстрация

Не применимо: в проекте нет эфемерного сетевого экземпляра продукта —
`DEMO_CMD` равен `— (сетевого брокера нет)` (`PROJECT.md:81`). Наблюдаемость обеспечивается
воспроизводимыми C++ тестами и записями прогонов, перечисленными выше; этот раздел не добавляет
независимого свидетельства.
