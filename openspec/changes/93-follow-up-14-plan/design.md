# Проектирование

## Architecture
Сохраняется существующая архитектура: настройки хранятся в Producer, а Producer::dispatch применяет их при отправке, очищает _cachedStorageBytes и направляет сообщение либо в сохранение, либо в буфер транзакции. ADR-0008, строки 42–43: «Два представления заголовков всегда синхронны. Любая правка поля jmsHeaders после сериализации обязана сопровождаться правкой _cachedStorageBytes». Дополняется только tests/DisableHeadersTest.cpp; производственный код, требования и ADR не меняются.
arch/0008-header-and-cached-bytes-invariant.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8
**Два представления заголовков всегда синхронны. Любая правка поля `jmsHeaders`
после сериализации обязана сопровождаться правкой `_cachedStorageBytes`.**

Практически:

1. Правишь поле заголовка — сразу же обнови кэш соответствующим `patch*`-методом
   `Message` (сегодня это `patchCachedDeliveryTime`; при появлении новых
   изменяемых заголовков заводятся такие же парные методы).
2. Присваиваешь `_cachedStorageBytes` — убедись, что заголовки уже приведены к
   финальному виду, либо синхронизируй кэш сразу после (как сделано в
   `Destination::replayFromStorage`). Порядок «сначала кэш, потом заголовок» —
   источник дефекта №3.
3. Синхронизация безусловна, даже когда ничего не менялось: вызов с текущим
   значением — дешёвый no-op, а рассуждение «здесь заголовок точно не трогали»
   ломается при следующей правке кода.
4. Альтернатива синхронизации — сбросить кэш (`_cachedStorageBytes.clear()`),
   заставив `recv` перечитать из хранилища. Корректно, но платит походом на диск;
   выбирать осознанно.

Проверка — пункт чек-листа ревью (Standard 13): при любой правке `jmsHeaders`
вне `fromBytes` ревьюер обязан убедиться, что кэш синхронизирован, и что тест
покрывает **персистентный** случай — на непересистентном сообщении дефект не
проявляется вовсе.

## Rollback
Откатить изолированную реализацию, сохранив исходные свидетельства и принятые контракты.

## Entity inventory
| Сущность | Kind | Роль |
|---|---|---|
| REQ-70-1 | concept | Первичный контракт независимости подсказок отключения заголовков |
| ADR-0008 | concept | Действующий инвариант синхронности заголовков и сериализованного кэша |
| Producer::setDisableMessageID | method | Переключает назначение ID на используемом Producer |
| Producer::setDisableMessageTimestamp | method | Переключает назначение timestamp независимо от ID |
| Producer::dispatch | method | Применяет настройки и выбирает обычную либо транзакционную отправку |
| Message::Headers::messageId | header | Наблюдаемое C++ представление JMSMessageID |
| Message::Headers::timestamp | header | Наблюдаемое представление JMSTimestamp |
| Message::_cachedStorageBytes | storage-field | Кэш, синхронность которого существенна для persistent сообщений |
| Session::commit | method | Завершает транзакционную отправку в проверяемом сценарии |
| DisableHeadersTest | test-suite | Существующий набор для дополнения критерием FollowUp14_plan |
| CurrentTestSuiteStorageDir и RemoveTestStorageDir | API | Существующие средства изоляции и очистки тестового хранилища |

## Закреплённые источники
openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:10-25

arch/0008-header-and-cached-bytes-invariant.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:40-64

server/src/message/Message.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:196-203

server/src/message/Message.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:222-222

server/src/session/Producer.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:45-48

server/src/session/Producer.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:99-123

server/src/session/Producer.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:54-69

server/src/session/Session.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:25-30

server/src/session/Session.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:93-104

tests/DisableHeadersTest.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-87

tests/DisableHeadersTest.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-27

tests/TestHelper.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-29

## Остаточные риски
Представленные фрагменты не содержат результатов запуска, поэтому исходный PASS ещё требует подтверждения. Проверка persistent сообщений необходима для свидетельства соблюдения ADR-0008, но этот критерий сам по себе не доказывает корректность всех путей изменения заголовков, восстановления из хранилища или уникальность ID после рестарта. Эти дополнительные обязательства не включаются в объём работы.
