# Объяснение изменения 85-expiration-prefix-type-v03

Объяснение относится к базе `8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8` и к закреплённой дельте
`REQ-85-1` (`openspec/changes/85-expiration-prefix-type-v03/specs/jakarta-message-contract/spec.md:5-15`).
Оно описывает изменившееся поведение и цену решения; оценка корректности остаётся у шлюзов и
принимающего человека.

## 1. Поведенческая дельта

Изменение затрагивает только фоновую очистку персистентного хранилища. Публичного API, сетевого
протокола, настроек и формата записи оно не добавляет и не меняет
(`openspec/changes/85-expiration-prefix-type-v03/proposal.md:8-20`).

| Наблюдаемая запись | До изменения | После изменения |
|---|---|---|
| Тип вне `Message::Type`, magic `0x02/0x03`, срок истёк | Sweep мог удалить запись: байт типа не проверялся, затем читался `expiration` (`docs/reviews/44-message-expiration-sweep.review.md:345-352`) | Запись сохраняется до чтения `expiration`: неизвестный тип получает `default: continue` (`server/src/storage/ConcurrentLinearStorage.cpp:266-276`) |
| Тип `UNDEFINED..OBJECT_MESSAGE` (`0..5`), срок истёк | Запись удаляется по прежнему правилу | Поведение сохранено: типы `0..5` проходят к проверке срока (`server/src/storage/ConcurrentLinearStorage.cpp:267-282`) |
| Тип `0..5`, срок не истёк | Запись сохраняется | Поведение сохранено (`server/src/storage/ConcurrentLinearStorage.cpp:277-282`) |
| Короткий префикс или magic не `0x02/0x03` | Запись пропускается | Поведение сохранено: обе проверки остались до нового условия (`server/src/storage/ConcurrentLinearStorage.cpp:264-265`) |

`UNDEFINED` остаётся допустимым типом: базовый `Message::type()` возвращает его
(`server/src/message/Message.h:298`), а `Message::toBytes()` выбирает для него `0x03`
(`server/src/message/Message.cpp:165-174`). Защищённый сценарий отдельно подаёт синтетический
префикс `0x02` с `UNDEFINED`, поэтому допустимость типа не смешивается с выбором версии писателем
(`openspec/changes/85-expiration-prefix-type-v03/specs/jakarta-message-contract/spec.md:14`,
`tests/ExpirationTest.cpp:195-225`).

```mermaid
flowchart TD
    A["Запись из Storage::scanPrefix"] --> B{"prefix не короче 43 байт?"}
    B -- "нет" --> K["Не трогать"]
    B -- "да" --> C{"magic равен 0x02 или 0x03?"}
    C -- "нет" --> K
    C -- "да" --> N{"НОВОЕ: тип входит в 0..5?"}
    N -- "нет" --> K
    N -- "да" --> E["Читать expiration по смещению 35"]
    E --> F{"expiration != 0 и nowMs >= expiration?"}
    F -- "да" --> R["Удалить запись"]
    F -- "нет" --> K
```

На схеме новое только условие `N`. До изменения поток после проверки magic сразу переходил к чтению
`expiration` (`server/src/storage/ConcurrentLinearStorage.cpp:264-278`).

## 2. Карта изменения структуры

Граница изменения проходит внутри `ConcurrentLinearStorage::sweepExpired`: добавлено одно membership-
условие для существующего `Message::Type` (`openspec/changes/85-expiration-prefix-type-v03/design.md:3-4`,
`server/src/storage/ConcurrentLinearStorage.cpp:266-276`). Новых сущностей, методов, полей и форматов
нет (`openspec/changes/85-expiration-prefix-type-v03/design.md:12-30`).

```mermaid
flowchart LR
    W["Worker: наступил срок sweep"] --> S["ConcurrentLinearStorage::sweepExpired"]
    S --> P["Storage::scanPrefix<br/>43 байта, бюджет 4096<br/>без изменений"]
    P --> D["Tom::dataPrefix<br/>без изменений"]
    S --> G["НОВОЕ: проверка Message::Type"]
    G --> X["Чтение expiration<br/>смещение 35, без изменений"]
    X --> M["Storage::remove<br/>без изменений"]
```

Неизменными остались размер префикса `43`, смещение `35`, бюджет `4096` и курсор
(`server/src/storage/ConcurrentLinearStorage.cpp:248-259`; `openspec/changes/85-expiration-prefix-type-v03/design.md:4`).
`Storage::scan` и `Tom::data` используются тестом только как способ увидеть полные байты неудалённых
записей (`server/src/storage/LinearStorage.cpp:362-381`; `tests/ExpirationTest.cpp:243-258`).

Заголовки и `_cachedStorageBytes` не изменяются, поэтому ADR-0008 не требует нового шага синхронизации:
его инвариант относится к правкам `jmsHeaders` после сериализации
(`arch/0008-header-and-cached-bytes-invariant.md:42-53`; `openspec/changes/85-expiration-prefix-type-v03/design.md:4`).

## 3. Изменённый сценарий во времени

Порядок внутри одного тика sweep изменился только одним шагом: перед чтением `expiration` теперь
проверяется тип. Это важно потому, что для неизвестного типа байты по смещению `35` уже не следует
интерпретировать как срок записи
(`openspec/changes/85-expiration-prefix-type-v03/specs/jakarta-message-contract/spec.md:5-6`;
`openspec/changes/85-expiration-prefix-type-v03/design.md:4`).

```mermaid
sequenceDiagram
    participant W as Worker
    participant S as sweepExpired
    participant L as LinearStorage
    W->>S: tick достиг sweep interval
    S->>L: scanPrefix(43, 4096, cursor)
    loop каждая запись пачки
        S->>S: длина >= 43 и magic 0x02/0x03
        S->>S: НОВОЕ: type ∈ 0..5?
        alt неизвестный тип
            S->>S: continue без чтения expiration
        else допустимый тип
            S->>S: прочитать expiration[35..42]
            alt expiration != 0 и nowMs >= expiration
                S->>L: remove(record)
            else живая запись
                S->>S: сохранить
            end
        end
    end
```

Частота запуска, синхронизация, граница пачки и переход курсора не изменились
(`server/src/storage/ConcurrentLinearStorage.cpp:209-225`, `server/src/storage/ConcurrentLinearStorage.cpp:248-259`).

## 4. Связь с намерением

Исходное наблюдение — риск тихого удаления записи при чтении случайного `expiration`, поэтому
предложенная мера ограничена проверкой `prefix[0]`
(`docs/reviews/44-message-expiration-sweep.review.md:345-352`). Дельта формулирует результат
`REQ-85-1`: неизвестный тип сохраняется, допустимые типы `0..5` обрабатываются как прежде
(`openspec/changes/85-expiration-prefix-type-v03/specs/jakarta-message-contract/spec.md:5-15`).

| Намерение | Реализация | Наблюдаемая привязка |
|---|---|---|
| Сохранить запись с типом `6/127/255` | `default: continue` до чтения `expiration` (`server/src/storage/ConcurrentLinearStorage.cpp:266-276`) | `ExpirationTest.UnknownRecordTypeIsPreserved` создаёт такие записи для `0x02` и `0x03` (`tests/ExpirationTest.cpp:195-224`) |
| Сохранить `UNDEFINED` среди допустимых типов | `case Message::UNDEFINED` в switch (`server/src/storage/ConcurrentLinearStorage.cpp:267-273`) | Синтетический `0x02` с `UNDEFINED` входит в перебор `0..5` (`tests/ExpirationTest.cpp:215-220`) |
| Удалять просроченные допустимые записи и сохранять живые | После проверки типа остаётся прежнее условие `expiration != 0 && nowMs >= expiration` (`server/src/storage/ConcurrentLinearStorage.cpp:277-282`) | Тест ждёт удаления допустимых просроченных записей и сверяет оставшиеся ID и байты (`tests/ExpirationTest.cpp:224-258`) |
| Сохранить совместимость `0x02/0x03` и `REQ-70-9` | Размер префикса, magic и раскладка не менялись (`server/src/storage/ConcurrentLinearStorage.cpp:248-259`) | Тест строит обе версии (`tests/ExpirationTest.cpp:195-205`); `MessageContractTest` проверяет `REQ-70-9` по записи conformance (`handoffs/current/85/runtime-output/conformance/result.json:9,28-33`) |
| Не добавить изменение в заголовки и кэш | В `sweepExpired` меняется только условие удаления; `jmsHeaders` и `_cachedStorageBytes` не затрагиваются (`server/src/storage/ConcurrentLinearStorage.cpp:248-284`) | Инвариант ADR-0008 остаётся в прежней области (`arch/0008-header-and-cached-bytes-invariant.md:42-53`) |

Наблюдаемые результаты в журнале:

- На базе защищённый критерий остался красным: `remaining.size() == 12` при ожидаемых `18`; разница
  соответствует шести неизвестным записям — трём типам в двух версиях формата
  (`handoffs/current/85/runtime-output/red/criterion.log:5-13`; `tests/ExpirationTest.cpp:195-224`).
- После реализации тот же критерий записан как `1/1`, `ExpirationTest` — `5/5`, а полный
  non-network набор — `183/183` в 29 наборах
  (`handoffs/current/85/runtime-output/conformance/criterion.log:1-11`,
  `handoffs/current/85/runtime-output/conformance/expiration-suite.log:1-19`,
  `handoffs/current/85/runtime-output/conformance/result.json:9,48`).
- В последнем НФТ-журнале — 15 путей, ABBA 9 повторов на сторону, максимум CPU-дельты `+3.47%` на
  `ClientAck_Batch_NonPersistent/1`, максимальный CV сторон `3.99% / 3.03%`, порог `+5%` и `CV <= 5%`
  (`handoffs/current/85/runtime-output/nfr/result.json:9-36`).
- В ASan-записи security критерий — `1/1`, `ExpirationTest` — `5/5`; полный прогон записан как
  `182/183` из-за `DeliveryContractTest.CrashAndDeadLetterMatrix`, который отдельно повторён как
  прошедший (`handoffs/current/85/runtime-output/security/result.json:9,18`,
  `handoffs/current/85/runtime-output/security/dlq-matrix-retry2.log:54-62`).

`WireContractTest` намеренно исключён из локального model-прогона conformance и остаётся внешней
блокирующей проверкой; отсутствие этой строки в таблице выше не означает снятия её требования
(`handoffs/current/85/runtime-output/conformance/result.json:9`,
`openspec/changes/85-expiration-prefix-type-v03/tasks.md:6-7`).

## 5. Точки решения

1. **Почему `UNDEFINED` разрешён.** Это не «шестой неизвестный код»: `Message` — базовый тип, его
   `type()` возвращает `UNDEFINED`, а сериализатор обязан выбрать для него `0x03`
   (`server/src/message/Message.h:298`; `server/src/message/Message.cpp:165-174`). Поэтому список
   допустимых значений начинается с `0`, а не с `1`
   (`openspec/changes/85-expiration-prefix-type-v03/specs/jakarta-message-contract/spec.md:5-14`).

2. **Почему не добавлена полная валидация записи.** Задача ограничена принадлежностью первого байта
   существующему `Message::Type`. Проверка не доказывает корректность остальной записи и не исключает
   совпадения допустимого типа и magic у иных данных; это явно записанная остаточная граница, а не
   недоговорённость (`openspec/changes/85-expiration-prefix-type-v03/design.md:58-59`).

3. **Как читать два НФТ-журнала.** В первом замере записаны две регрессии: `+7.58%` на
   `ClientAck_Batch_NonPersistent/1000` и `+5.40%` на `Topic_AutoAck_NonPersistent_RoundTrip`,
   поэтому его итог — `rejected`
   (`handoffs/current/85/runtime-output/mini-pc-2/received/summary.json:2,126-143`,
   `handoffs/current/85/runtime-output/mini-pc-2/received/summary.json:26-43`). В последнем замере
   `ClientAck_Batch_NonPersistent/1000` даёт `+0.42%`, а `Topic_AutoAck_NonPersistent_RoundTrip`
   — `-0.34%`; максимум равен `+3.47%`
   (`handoffs/current/85/runtime-output/mini-pc-3/received/summary.json:2,40-43,126-143`;
   `handoffs/current/85/runtime-output/nfr/recalc.json:10-11`). Хэш `candidate_sources` в обоих запросах
   один — `4396fc653a620d68f3f36d85f7e84d8c8ec46bfbb4f34ae75b3a10f341ce4bbe`
   (`handoffs/current/85/runtime-output/mini-pc-2/request.json:1`;
   `handoffs/current/85/runtime-output/mini-pc-3/request.json:1`). В записи последней сборки указан новый
   benchmark target `tiny_mq_bench` вместо прежнего `tiny_mq`
   (`handoffs/current/85/runtime-output/mini-pc-3/retained/nfr-build.json:1`), поэтому два журнала
   нельзя смешивать как один и тот же замер; для решения доступны оба, включая ранее отклонённый.

4. **Сетевой контур остаётся отдельным рубежом.** Локальные логи conformance прямо говорят, что
   `WireContractTest` не запускался в model-инструментах и остаётся для доверенного контроллера
   (`handoffs/current/85/runtime-output/conformance/result.json:9`); stop-condition также требует
   сохранить сетевые проверки и блокирующее действие НФТ
   (`openspec/changes/85-expiration-prefix-type-v03/tasks.md:6-7`).

## 6. Цена отката

Реализация изолирована: единственная продуктовая правка — 11 строк в `sweepExpired` с проверкой
шести значений `Message::Type` (`server/src/storage/ConcurrentLinearStorage.cpp:266-276`). Откат этого
условия возвращает прежний порядок «magic → чтение expiration → удаление»; формат, API, заголовки,
кэш и уже сохранённые записи не требуют преобразования
(`openspec/changes/85-expiration-prefix-type-v03/design.md:3-10`).

Обратная сторона отката — восстановление прежнего риска: запись с неизвестным типом, современным magic
и прошедшим сроком снова становится кандидатом на удаление, а исходный RED показывает потерю шести
таких записей (`handoffs/current/85/runtime-output/red/criterion.log:5-13`). Изменение не восстанавливает
записи, уже удалённые прежней версией: оно не добавляет миграцию или импорт, а меняет только условие
будущего удаления (`openspec/changes/85-expiration-prefix-type-v03/design.md:4,9-10`).

## 7. Демонстрация

Поведение наблюдаемо через защищённый тест. На подготовленном окружении из `PROJECT.md`
(`PROJECT.md:111-123`) человек может выполнить:

```bash
cmake --preset debug -DENABLE_TESTS=ON
cmake --build --preset debug --parallel
(cd cmake-build-debug && ./tiny_mq --gtest_filter=ExpirationTest.UnknownRecordTypeIsPreserved)
```

После изменения команда печатает `[  PASSED  ] 1 test`
(`handoffs/current/85/runtime-output/conformance/criterion.log:1-11`). Сценарий создаёт неизвестные
типы `6`, `127`, `255` и допустимые типы `0..5` в обеих версиях, дожидается удаления допустимых
просроченных записей, затем сверяет ID и полные байты сохранившихся записей
(`tests/ExpirationTest.cpp:187-260`).

Для наблюдения «до» нужна отдельная рабочая копия базы `8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8` с
тем же защищённым тестом:

```bash
git worktree add /tmp/tiny-mq-85-base 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8
cp tests/ExpirationTest.cpp /tmp/tiny-mq-85-base/tests/ExpirationTest.cpp
cd /tmp/tiny-mq-85-base
cmake --preset debug -DENABLE_TESTS=ON
cmake --build --preset debug --parallel
(cd cmake-build-debug && ./tiny_mq --gtest_filter=ExpirationTest.UnknownRecordTypeIsPreserved)
```

Сохранённый запуск даёт `remaining.size() == 12` против ожидавшихся `18` и завершается
`[  FAILED  ] ExpirationTest.UnknownRecordTypeIsPreserved` (`handoffs/current/85/runtime-output/red/criterion.log:1-22`). Внешний сетевой стенд в эту
демонстрацию не входит: изменение не меняет wire-протокол, а `WireContractTest` остаётся отдельной
блокирующей проверкой (`openspec/changes/85-expiration-prefix-type-v03/proposal.md:11-15`,
`handoffs/current/85/runtime-output/conformance/result.json:9`).
