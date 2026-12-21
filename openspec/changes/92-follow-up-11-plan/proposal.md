# Проверка снимка ObjectMessage после send и commit
Owner: Александр Бычук
Компонент: tiny-mq

## Problem
Для REQ-92-1 требуется дополнить тестовое покрытие существующего поведения REQ-70-2 без изменения продукта. Закреплённый источник repo:openspec/specs/jakarta-message-contract/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-70-2 содержит требование: «Мутация исходного поля или массива после завершения отправки не меняет переданный экземпляр». В предоставленном ObjectMessageTest обычная persistent-доставка проверяет сохранение body и className, но не независимость доставленной копии от последующей мутации исходного сообщения.

## Outcome
Проверить сохранение непрозрачных body и className ObjectMessage и независимость доставленной копии от мутации исходного сообщения после send для обычной отправки и commit в обоих режимах persistence. ObjectMessageTest содержит только обычную persistent-доставку. MessageContractTest.BodyRoundTrip проверяет сериализацию ObjectMessage, а мутации проверяет на TextMessage. Продукт не менять.

## Constraints
Existing requirement and accepted ADR only.

## Success criteria
REQ-92-1: ObjectMessageTest.FollowUp11_plan; обязательные cpp-проверки и НФТ сохраняют блокирующее действие.

## Cancellation criteria
Новый смысл, конфликт ADR, отсутствие полномочий или расширение области требуют решения владельца до зависимой работы.

## Expected effect
Проверить сохранение непрозрачных body и className ObjectMessage и независимость доставленной копии от мутации исходного сообщения после send для обычной отправки и commit в обоих режимах persistence. ObjectMessageTest содержит только обычную persistent-доставку. MessageContractTest.BodyRoundTrip проверяет сериализацию ObjectMessage, а мутации проверяет на TextMessage. Продукт не менять.
