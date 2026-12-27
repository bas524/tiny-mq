# Задача сопровождения

## ADDED Requirements

### Requirement: Проверка типа записи в expiration sweep — REQ-85-1, черновик редакции 0.3
Expiration sweep SHALL сохранять записи с байтом типа вне существующего Message::Type, даже когда prefix имеет современный magic и прошедший срок. Допустимые типы UNDEFINED=0, TEXT_MESSAGE=1, STREAM_MESSAGE=2, BYTES_MESSAGE=3, MAP_MESSAGE=4, OBJECT_MESSAGE=5 сохраняют прежнюю обработку истечения v02/v03.

ID: `REQ-85-1`
Источник: repo:docs/reviews/44-message-expiration-sweep.review.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#m1-m2-m5
Источник: repo:docs/jms-spec/44-message-expiration-sweep.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#persistence-wire-implications

#### Scenario: UnknownRecordTypeIsPreserved

- **WHEN** В хранилище находятся записи с неизвестными кодами типа 6, 127 и 255, magic v02/v03 и прошедшим expiration; рядом находятся живые и просроченные записи всех шести допустимых типов обеих версий. Защищённый критерий ExpirationTest.UnknownRecordTypeIsPreserved использует синтетические префиксы независимо от тела. Синтетический v02 с типом UNDEFINED проверяется как допустимый префикс, хотя toBytes базового Message выбирает v03. Завершение обработки подтверждается удалением допустимых просроченных записей, включая завершающие записи каждого набора.
- **THEN** REQ-85-1: записи с байтом типа вне существующего Message::Type сохраняются с исходными ID и байтами даже при современном magic и прошедшем expiration. Допустимые просроченные записи v02/v03 удаляются по прежнему правилу, живые сохраняются; UNDEFINED остаётся допустимым типом. Неизменяемый критерий — ExpirationTest.UnknownRecordTypeIsPreserved. Сохраняются REQ-70-9, обязательные cpp-проверки, сетевые проверки и блокирующее действие НФТ. До реализации требуется новая независимая критика точной редакции; исправление продукта подтверждается поведенческим RED на исходной базе и последующей независимой проверкой.
- Test: `ExpirationTest.UnknownRecordTypeIsPreserved`
