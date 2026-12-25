# Объяснение изменения — 92 Проверка снимка ObjectMessage после send и commit

> **Это вход человеческого решения** (AEF, Стандарт 4), а не подтверждение корректности.
> Каждое утверждение ниже связано с дельтой спецификации-факта, отчётом шлюза, журналом
> прогона или строкой исходника. Решение о приёмке, архивировании и слиянии остаётся за
> человеком.
>
> Класс документа до приёмки — рабочий вход решения; после приёмки — K4.

- **Спецификация-источник:** `openspec/specs/jakarta-message-contract/spec.md:47-56` (`REQ-70-2`)
- **Адресат решения:** Owner — Александр Бычук (`openspec/changes/92-follow-up-11-plan/proposal.md:2`)
- **Дельта:** `openspec/changes/92-follow-up-11-plan/specs/jakarta-message-contract/spec.md:5-15` (`REQ-92-1`)
- **Отчёты шлюзов:**
  `handoffs/current/92/runtime-output/reviewer/result.json:2-7`,
  `handoffs/current/92/runtime-output/conformance/result.json:2-9`,
  `handoffs/current/92/runtime-output/nfr/result.json:2-10`,
  `handoffs/current/92/runtime-output/security/result.json:2-12`,
  `handoffs/current/92/runtime-output/docwriter/result.json:2-6`;
  полные прогоны — ссылки в разделе 4
- **Составлено:** `claude-deepseek-flash`, 2026-12-25 — стадия объяснения, независима от агента-автора

## 1. Что изменится в поведении

**В наблюдаемом поведении продукта — ничего.** Изменение test-only: дифф относительно базы
меняет только `tests/ObjectMessageTest.cpp` и добавляет постановку change 92; продуктовые
исходники `server/` и `clients/cpp/` побайтово не изменены
(`handoffs/current/92/runtime-output/docwriter/logs/documentation-scope.log:1-7`;
`handoffs/current/92/runtime-output/nfr/nfr-analysis.log:4-11`). Требование `REQ-92-1` прямо
фиксирует, что проверяется уже принятое поведение, а поведенческое исправление в работу не
входит (`openspec/changes/92-follow-up-11-plan/specs/jakarta-message-contract/spec.md:6,14`).

| Что изменится для сопровождающего | Было | Стало | Источник |
|---|---|---|---|
| Подтверждение независимости доставленной копии `ObjectMessage` | `ObjectMessageTest` проверял только обычную persistent-доставку и сохранение `body`/`className` без мутации исходника (`testPersistentSendRecv`); в `MessageContractTest.BodyRoundTrip` мутации проверялись на `TextMessage` | `ObjectMessageTest.FollowUp11_plan` перебирает четыре сочетания: обычная отправка и `commit`, каждое с `PERSISTENT` и `NOT_PERSISTENT`; после завершения `send`/`commit` исходное сообщение меняется через `setBody`, затем принимается доставленный экземпляр | `openspec/changes/92-follow-up-11-plan/proposal.md:6,9`; `tests/ObjectMessageTest.cpp:52-72,74-119` |
| Критерий приёмки | Отдельного теста на сочетание «обычная отправка / commit × PERSISTENT / NOT_PERSISTENT» не было | Критерий приёмки — `ObjectMessageTest.FollowUp11_plan` | `openspec/changes/92-follow-up-11-plan/specs/jakarta-message-contract/spec.md:14-15` |

```mermaid
flowchart LR
    Out["out: исходные body и className"] -->|"send / commit"| Queue["очередь"]
    Queue -->|"recv"| Delivered["in: доставленная копия"]
    Out -.->|"NEW: setBody(replacement) после send / commit"| Changed["out: заменённые значения"]
    Changed -.->|"не должна влиять"| Delivered
```

**Что НЕ изменилось, хотя можно было ожидать:**

- `ObjectMessage` по-прежнему непрозрачно хранит сериализованные байты `body` и подсказку
  `className`; `setBody` заменяет оба значения, `copy()` копирует значение
  (`server/src/message/ObjectMessage.cpp:26-30,54`; `openspec/changes/92-follow-up-11-plan/design.md:4`).
- Формат хранения (`dataAsBytes`/`setDataFromBytes`), продуктовые заголовки, кэш
  `_cachedStorageBytes` и инвариант ADR-0008 не затронуты
  (`server/src/message/ObjectMessage.cpp:58-75`; `arch/0008-header-and-cached-bytes-invariant.md:8-17`;
  `openspec/changes/92-follow-up-11-plan/design.md:4-5`).
- Публичный API, wire-команды и клиентская документация не менялись: действующий
  `docs/client-guide.md` уже описывает `ObjectMessage` как непрозрачные байты и имя класса
  (`handoffs/current/92/runtime-output/docwriter/result.json:5-6`;
  `handoffs/current/92/runtime-output/docwriter/logs/documentation-scope.log:8-12`).

**Границы утверждения.** Сценарий не проверяет мутацию исходного сообщения между `send` и
`commit`, восстановление после перезапуска и Java-сериализацию объектов; сохранность
`body`/`className` сама по себе не доказывает синхронность всех заголовков и кэшированных
байтов по ADR-0008 (`openspec/changes/92-follow-up-11-plan/design.md:71-72`).

## 2. Что изменилось в устройстве

Не применимо: продуктовые исходники не изменялись, новых типов, полей, заголовков, форматов
хранения, wire-команд и зависимостей нет
(`handoffs/current/92/runtime-output/docwriter/logs/documentation-scope.log:1-7`;
`handoffs/current/92/runtime-output/reviewer/result.json:7`). Границы и зависимости продукта
не затронуты, инвариант ADR-0008 сохранён
(`openspec/changes/92-follow-up-11-plan/design.md:4-5`;
`arch/0008-header-and-cached-bytes-invariant.md:8-17`).

## 3. Изменённый сценарий проверки

Продуктовый жизненный цикл не менялся; ниже — только новый проверочный сценарий
`FollowUp11_plan`. Он использует существующие `Connection`, `Session`, `Producer`, `Consumer`,
in-process `Exchange` и временный каталог хранилища тестового набора
(`tests/ObjectMessageTest.cpp:20-27,78-92`).

```mermaid
sequenceDiagram
    participant T as ObjectMessageTest.FollowUp11_plan
    participant S as Session отправителя и Producer
    participant M as ObjectMessage out
    participant C as Consumer
    loop обычная отправка или commit, PERSISTENT или NOT_PERSISTENT
        T->>S: createObjectMessage(originalBody, originalClassName, reliability)
        T->>S: send(out)
        opt SESSION_TRANSACTED
            T->>S: commit()
        end
        Note over T,M: NEW: мутация исходного сообщения после завершения отправки
        T->>M: setBody(replacementBody, replacementClassName)
        T->>C: recv()
        C-->>T: delivered
        Note over T: NEW: type == OBJECT_MESSAGE, body и className равны исходным
    end
```

1. Внешний цикл перебирает `transacted` (`false`, `true`), внутренний — `reliability`
   (`PERSISTENT`, `NOT_PERSISTENT`) (`tests/ObjectMessageTest.cpp:76-77`). Для каждого
   сочетания создаются отдельные `Connection`, `Session` отправителя (`AUTO_ACKNOWLEDGE`
   или `SESSION_TRANSACTED`) и получателя (`AUTO_ACKNOWLEDGE`); имя очереди различает режим
   отправки и persistence (`tests/ObjectMessageTest.cpp:78-92`).
2. Исходные и заменяющие значения намеренно различны; исходные `body` (шесть байт, включая
   `0`, `-128`, `127`, `-1`, `42`, `0`) и `className` (`com.example.OpaqueOriginal`) непусты и
   непрозрачны (`tests/ObjectMessageTest.cpp:94-98`).
3. Для обычной отправки мутация выполняется сразу после `send`; для транзакционной — после
   `commit` (`tests/ObjectMessageTest.cpp:99-103`).
4. Сначала проверяется, что исходный экземпляр действительно изменился, затем вызывается
   `recv` и проверяются тип `OBJECT_MESSAGE`, исходные `body` и `className` доставленного
   экземпляра и отличие от уже изменённого источника
   (`tests/ObjectMessageTest.cpp:103-116`). Это прямое исполнение сценария `REQ-92-1`
   (`openspec/changes/92-follow-up-11-plan/specs/jakarta-message-contract/spec.md:13-14`).

## 4. Связь с намерением

| Требование | Чем закрыто | Чем подтверждено |
|---|---|---|
| `REQ-92-1` — проверка снимка `ObjectMessage` после `send` и `commit` | `tests/ObjectMessageTest.cpp:74-119` (`ObjectMessageTest.FollowUp11_plan`); дельта `openspec/changes/92-follow-up-11-plan/specs/jakarta-message-contract/spec.md:5-15` | Защищённый тест — 1/1; фокусная группа — 5/5; `ObjectMessageTest.*` — 4/4; полный прогон — 195/195 (ссылки ниже) |
| `REQ-70-2` — «Мутация исходного поля или массива после завершения отправки не меняет переданный экземпляр» | Продукт не менялся: `ObjectMessage::setBody` меняет исходник, `copy()` копирует значение (`server/src/message/ObjectMessage.cpp:26-30,54`); требование в спецификации-факте `openspec/specs/jakarta-message-contract/spec.md:47-56` | Новый сценарий наблюдает это для четырёх сочетаний (`tests/ObjectMessageTest.cpp:74-119`) |

Расхождений между формулировкой `REQ-92-1` и тем, что добавлено в тест, в доступных
источниках не заявлено; ожидаемая семантика не менялась
(`openspec/changes/92-follow-up-11-plan/specs/jakarta-message-contract/spec.md:14`).

Наблюдаемые результаты переданных прогонов (здесь приведены отчёты шлюзов, а не собственный
вердикт объяснения):

- **Reviewer:** `technical_verdict: passed`, `status: approved`; собственный прогон
  `ObjectMessageTest.*` — 4/4, полный прогон — 195/195; `trace.py tests` — 0 ошибок,
  `openspec validate` — 0 ошибок
  (`handoffs/current/92/runtime-output/reviewer/result.json:2-7`;
  `handoffs/current/92/runtime-output/reviewer/verify-objectmessage.log:1-17`;
  `handoffs/current/92/runtime-output/reviewer/trace-tests.log:1`;
  `handoffs/current/92/runtime-output/reviewer/openspec-validate.log:3`;
  `handoffs/current/92/runtime-output/check-dc6d3337ab8e4fb6a43c0094ef012ab0.json`;
  `handoffs/current/92/runtime-output/check-ea758513cc79408894b307611709b297.json`).
- **Conformance:** `technical_verdict: passed`, `status: approved`; защищённый тест — 1/1,
  фокусная группа `ObjectMessageTest.*` + `MessageContractTest.BodyRoundTrip` — 5/5, полный
  прогон — 195/195
  (`handoffs/current/92/runtime-output/conformance/result.json:2-9`;
  `handoffs/current/92/runtime-output/conformance/followup11.log:1-11`;
  `handoffs/current/92/runtime-output/conformance/focused.log:1-23`;
  `handoffs/current/92/runtime-output/check-033802910f194eff9026a814b595abf4.json`).
- **НФТ:** первый замер (`mini-pc-2`) записан с `technical_verdict: rejected`:
  `ClientAck_Batch_NonPersistent/1000` — `+8,99746382726747%`
  (`handoffs/current/92/runtime-output/mini-pc-2/retained/verification.json:167-181,319`);
  промежуточная запись шлюза объясняет дельту ростом нагрузки при побайтово идентичном
  продуктовом коде (`handoffs/current/92/runtime-output/observer/505a2205788542ada1938abff558a87e-last.json:8`).
  В независимом замере `mini-pc-3` зафиксированы `technical_verdict: passed` и максимум
  `+1,5038%` при пороге `+5%`; итоговая запись шлюза — `approved` (горячий путь не затронут,
  N/A) (`handoffs/current/92/runtime-output/nfr/nfr-analysis.log:15-20`;
  `handoffs/current/92/runtime-output/mini-pc-3/retained/verification.json:544`;
  `handoffs/current/92/runtime-output/nfr/result.json:2-10`).
- **Security:** итог шлюза — `N/A`, `technical_verdict: not_applicable`; наблюдавшиеся
  прогоны завершены с `exit 0`: защищённый тест — 1/1, отфильтрованный ASan-набор — 194/194
  (включая `ObjectMessageTest.FollowUp11_plan`), полный прогон — 195/195
  (`handoffs/current/92/runtime-output/security/result.json:2-12`;
  `handoffs/current/92/runtime-output/check-e5a89c06892d433d9339d6005d07cdf5.json`;
  `handoffs/current/92/runtime-output/check-842fada2f3b54121a058072a9b8ca9e4.json`).
- **Docwriter:** `technical_verdict: passed`, `status: documented`, `product_delta: null`;
  документ клиента уже описывает `ObjectMessage` как непрозрачные байты и имя класса, поэтому
  новых правок документации нет
  (`handoffs/current/92/runtime-output/docwriter/result.json:2-6`;
  `handoffs/current/92/runtime-output/docwriter/logs/documentation-scope.log:1-12`;
  `handoffs/current/92/runtime-output/docwriter/logs/openspec-validate.log:3`).

## 5. Точки решения

| Развилка | Что выбрано | Кто решил или что зафиксировало | Источник |
|---|---|---|---|
| Исправлять продукт или только дополнить проверку уже принятого поведения? | Продукт не менять; добавить только `ObjectMessageTest.FollowUp11_plan` и дельту | Owner и требование `REQ-92-1` | `openspec/changes/92-follow-up-11-plan/proposal.md:2,9,12`; `openspec/changes/92-follow-up-11-plan/specs/jakarta-message-contract/spec.md:6,14` |
| Как подтвердить PASS, если в модельной среде отсутствовали Debug/Release-каталоги и тестовый бинарник? | Проверка остановлена как `paused` с `wait_reason: environment`; исполнение передано доверенному контроллеру, после чего получены receipts и собственные прогоны reviewer/conformance/security | Оркестратор и доверенный runtime | `handoffs/current/92/runtime-output/observer/b74aea2324ec4608b2b8a8e3325a8cd8-last.json:2-7`; `handoffs/current/92/runtime-output/check-dc6d3337ab8e4fb6a43c0094ef012ab0.json`; `handoffs/current/92/runtime-output/check-033802910f194eff9026a814b595abf4.json` |
| Первый НФТ-замер дал `rejected`, более поздний — `passed`. Какой результат оставить? | Сохранены оба: первый — в свидетельствах `mini-pc-2`; итоговый НФТ-пакет опирается на независимый `mini-pc-3` (`passed`, максимум `+1,5038%` < `+5%`) и фиксирует, что продуктовые файлы побайтово совпадают с базой (N/A) | НФТ-шлюз и доверенный runtime | `handoffs/current/92/runtime-output/mini-pc-2/retained/verification.json:167-181,319`; `handoffs/current/92/runtime-output/observer/505a2205788542ada1938abff558a87e-last.json:8`; `handoffs/current/92/runtime-output/nfr/result.json:2-10` |
| Как далеко простирается утверждение нового теста? | Ограничено четырьмя сочетаниями `send`/`commit` × persistence и сохранностью `body`/`className` после мутации; мутация между `send` и `commit`, рестарт, Java-сериализация и общая синхронность заголовков не проверяются | Постановка (`design.md`) | `openspec/changes/92-follow-up-11-plan/design.md:71-72` |

## 6. Цена отката

- **Откатывается:** удаление `ObjectMessageTest.FollowUp11_plan`, возврат
  `tests/ObjectMessageTest.cpp` к базовому состоянию и удаление постановки change 92;
  продуктовые исходники не затрагиваются
  (`openspec/changes/92-follow-up-11-plan/design.md:30-31`;
  `handoffs/current/92/runtime-output/docwriter/logs/documentation-scope.log:1-7`).
- **Уже необратимо:** нет — формат данных, публичный контракт, wire-команды и внешние эффекты
  не менялись (`openspec/changes/92-follow-up-11-plan/design.md:4`;
  `handoffs/current/92/runtime-output/docwriter/result.json:5-6`).
- **Класс обратимости** (Стандарт 21): **обратимое** — откат ограничен тестом и рабочей
  постановкой; правило `Rollback` требует сохранить исходные свидетельства и принятые
  контракты (`openspec/changes/92-follow-up-11-plan/design.md:30-31`).

## 7. Демонстрация

Сетевого брокера нет (`PROJECT.md:81`): тест использует in-process `Exchange` и временный
каталог хранилища (`tests/ObjectMessageTest.cpp:20-27,78`). Демонстрация показывает, что на
закреплённой базе теста не было, а на кандидате он появляется и проходит.

```bash
# До: на закреплённой базе теста FollowUp11_plan нет.
git show 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:tests/ObjectMessageTest.cpp | rg -n 'FollowUp11_plan'
# Ожидается: пустой вывод.

# После: собрать проверочную конфигурацию и запустить защищённый критерий.
export VCPKG_ROOT=<подготовленный vcpkg 2026.06.24>
cmake --preset debug -DENABLE_TESTS=ON
cmake --build --preset debug --parallel
(cd cmake-build-debug && ./tiny_mq --gtest_filter=ObjectMessageTest.FollowUp11_plan)
# Ожидается: [ RUN      ] ObjectMessageTest.FollowUp11_plan
#            [       OK ] ObjectMessageTest.FollowUp11_plan
#            [  PASSED  ] 1 test.
```

Команды соответствуют проектному контракту (`PROJECT.md:117-119`). Зафиксированный вывод
такого прогона — `handoffs/current/92/runtime-output/conformance/followup11.log:1-11`;
расширенный прогон `ObjectMessageTest.*` + `MessageContractTest.BodyRoundTrip` —
`handoffs/current/92/runtime-output/conformance/focused.log:1-23`.
