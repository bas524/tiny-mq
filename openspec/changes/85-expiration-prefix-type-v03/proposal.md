# Проверка типа записи в expiration sweep — REQ-85-1, черновик редакции 0.3
Owner: Александр Бычук
Компонент: tiny-mq

## Problem
На базе 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8 sweepExpired проверяет длину префикса и magic v02/v03, но не проверяет байт типа перед чтением expiration. Первичный источник repo:docs/reviews/44-message-expiration-sweep.review.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#m1-m2-m5, строки 351–352: «но цена ошибки — тихое удаление сообщения. Оставляю как follow-up: дешевле всего дополнительно провалидировать prefix[0] на принадлежность enum'у Message::type().» REQ-85-1 ограничивает исправление сохранением записей с неизвестным типом; обработка допустимых типов и совместимость REQ-70-9 сохраняются.

## Outcome
Expiration sweep SHALL сохранять записи с байтом типа вне существующего Message::Type, даже когда prefix имеет современный magic и прошедший срок. Допустимые типы UNDEFINED=0, TEXT_MESSAGE=1, STREAM_MESSAGE=2, BYTES_MESSAGE=3, MAP_MESSAGE=4, OBJECT_MESSAGE=5 сохраняют прежнюю обработку истечения v02/v03.

## Constraints
Только дополнительная проверка существующего типа записи. Не менять формат, размер prefix, бюджет 4096, курсор, синхронизацию, expiry comparison, serialization или header/cache. UNDEFINED — допустимый тип базового Message; toBytes пишет для него v03. Сохранить REQ-70-9 и ADR-0008.

## Success criteria
REQ-85-1: ExpirationTest.UnknownRecordTypeIsPreserved; обязательные cpp-проверки и НФТ сохраняют блокирующее действие.

## Cancellation criteria
Новый смысл, конфликт ADR, отсутствие полномочий или расширение области требуют решения владельца до зависимой работы.

## Expected effect
Expiration sweep SHALL сохранять записи с байтом типа вне существующего Message::Type, даже когда prefix имеет современный magic и прошедший срок. Допустимые типы UNDEFINED=0, TEXT_MESSAGE=1, STREAM_MESSAGE=2, BYTES_MESSAGE=3, MAP_MESSAGE=4, OBJECT_MESSAGE=5 сохраняют прежнюю обработку истечения v02/v03.
