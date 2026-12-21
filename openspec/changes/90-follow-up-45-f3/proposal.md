# REQ-90-1: покрытие приоритетов при восстановлении durable-подписки
Owner: Александр Бычук
Компонент: tiny-mq

## Problem
Замечание 45/F3 фиксирует пробел проверки существующего поведения: «Durable subscriber replay path не покрыт priority-тестом». Источник отдельно указывает: «F3 (durable subscriber priority test) — стоит завести в `tests/DurableSubscriberTest.cpp` отдельной спеки, не здесь». Черновик ограничен тестом DurableSubscriberTest.FollowUp45_f3 для существующего legacy C++ API. Новое поведение продукта не вводится.

## Outcome
Durable subscriber replay path не покрыт priority-тестом info ОСТАЁТСЯ. Out-of-scope спеки 45 (она про dequeue ordering). `Destination::replayFromStorage` shared с queue-family, transitively covered.

## Constraints
Только указанный пункт и существующий API. Сохранить действующие требования и ADR.

## Success criteria
REQ-90-1: DurableSubscriberTest.FollowUp45_f3; обязательные cpp-проверки и НФТ сохраняют блокирующее действие.

## Cancellation criteria
Новый смысл, конфликт ADR, отсутствие полномочий или расширение области требуют решения владельца до зависимой работы.

## Expected effect
Durable subscriber replay path не покрыт priority-тестом info ОСТАЁТСЯ. Out-of-scope спеки 45 (она про dequeue ordering). `Destination::replayFromStorage` shared с queue-family, transitively covered.
