# Покрытие сохранения пользовательских заголовков при send и commit
Owner: Александр Бычук
Компонент: tiny-mq

## Problem
Для REQ-91-1 требуется дополнить регрессионное покрытие принятого REQ-70-1 без изменения продукта. Закреплённый источник repo:openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-70-1 прямо устанавливает: «Конверт SHALL сохранить пользовательские `JMSCorrelationID`, `JMSReplyTo`, `JMSType`». Сценарий V03DeliveryAndTransaction распространяет сохранение расширенных заголовков на persistent и non-persistent сообщения при обычной отправке и commit. Существующий тест этого сценария проверяет бинарный correlation ID, но не проверяет replyTo и type.

## Outcome
Проверить сохранение пользовательских correlation ID, replyTo и type при обычной отправке и commit для persistent и non-persistent сообщений. Существующий MessageHeadersTest проверяет сериализацию, V03DeliveryAndTransaction проверяет correlation ID, но не replyTo и type. Добавить регрессионное покрытие принятого поведения без изменения продукта.

## Constraints
Existing requirement and accepted ADR only.

## Success criteria
REQ-91-1: MessageContractTest.FollowUp10_plan; обязательные cpp-проверки и НФТ сохраняют блокирующее действие.

## Cancellation criteria
Новый смысл, конфликт ADR, отсутствие полномочий или расширение области требуют решения владельца до зависимой работы.

## Expected effect
Проверить сохранение пользовательских correlation ID, replyTo и type при обычной отправке и commit для persistent и non-persistent сообщений. Существующий MessageHeadersTest проверяет сериализацию, V03DeliveryAndTransaction проверяет correlation ID, но не replyTo и type. Добавить регрессионное покрытие принятого поведения без изменения продукта.
