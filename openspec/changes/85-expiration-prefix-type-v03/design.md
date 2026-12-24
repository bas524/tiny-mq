# Проектирование

## Architecture
Изменение ограничено дополнительной проверкой существующего Message::Type в server/src/storage/ConcurrentLinearStorage.cpp, внутри sweepExpired, до чтения expiration. Допустимы UNDEFINED=0, TEXT_MESSAGE=1, STREAM_MESSAGE=2, BYTES_MESSAGE=3, MAP_MESSAGE=4 и OBJECT_MESSAGE=5. Размер префикса остаётся 43 байта, смещение expiration — 35, бюджет — 4096 записей; курсор, синхронизация, сравнение expiration != 0 && nowMs >= expiration, сериализация, формат хранения и API сохраняются. Заголовки и кэш не изменяются, поэтому сохраняется инвариант ADR-0008 о синхронности jmsHeaders и _cachedStorageBytes. Storage::scan возвращает полные данные неудалённых записей через Tom::data, что позволяет защищённому критерию сравнивать сохранённые байты с переданными в append.
arch/0008-header-and-cached-bytes-invariant.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8
**Два представления заголовков всегда синхронны. Любая правка поля `jmsHeaders`
после сериализации обязана сопровождаться правкой `_cachedStorageBytes`.**

## Rollback
Откатить изолированную реализацию, сохранив исходные свидетельства и принятые контракты.

## Entity inventory
| Сущность | Kind | Роль |
|---|---|---|
| Message::Type | type | Существующее множество допустимых кодов записи 0–5, включая UNDEFINED. |
| Message::type | method | Подтверждает UNDEFINED как тип базового Message. |
| Message::toBytes | method | Подтверждает выбор v03 для UNDEFINED без изменения сериализации. |
| hasStorageHeaders | method | Существующая проверка magic v02/v03. |
| ConcurrentLinearStorage::sweepExpired | method | Единственная область дополнительной проверки типа перед чтением expiration. |
| Storage::scanPrefix | method | Ограниченное чтение префиксов с прежним бюджетом и курсором. |
| Storage::scan и Tom::data | method | Наблюдение полных исходных байтов только неудалённых записей. |
| Header::uuid и Header::deleted | storage-field | Идентификация сохранённых записей и исключение удалённых при scan. |
| ExpirationTest.UnknownRecordTypeIsPreserved | test-suite | Неизменяемый критерий REQ-85-1 для неизвестных типов и допустимых префиксов v02/v03. |
| CurrentTestSuiteStorageDir и RemoveTestStorageDir | method | Существующие помощники выбора и очистки каталога тестовой фикстуры. |
| REQ-70-9 и ADR-0008 | concept | Сохраняемые ограничения совместимости хранения и синхронности заголовков с кэшем. |

## Закреплённые источники
docs/reviews/44-message-expiration-sweep.review.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:345-352

openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:222-248

server/src/message/Message.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:161-174

server/src/message/Message.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:46-48

server/src/message/Message.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:191-193

server/src/message/Message.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:298-298

server/src/storage/ConcurrentLinearStorage.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:209-224

server/src/storage/ConcurrentLinearStorage.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:248-273

server/src/storage/LinearStorage.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:157-170

server/src/storage/LinearStorage.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:362-421

server/src/storage/LinearStorage.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:25-34

server/src/storage/LinearStorage.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:41-55

tests/ExpirationTest.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-185

tests/ExpirationTest.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-27

tests/TestHelper.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-29

## Остаточные риски
Проверка принадлежности типа enum не доказывает корректность всей записи и не исключает совпадения допустимого типа и современного magic у иных данных. Полная валидация формата выходит за утверждённую границу. Защищённый критерий проверяет обработку префиксов и сохранность байтов, а не десериализацию тел. Представленные фрагменты подтверждают механизм наблюдения через scan и очистку тестового каталога, но не заменяют фактический RED, полный cpp-набор, сетевые проверки и НФТ. Свидетельства должны сохраняться в действующем журнале handoffs/current/85/; приёмка остаётся в PR.
