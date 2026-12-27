# Проектирование

## Architecture
Сохраняются действующие требования и положения ADR-0009: отдельное состояние доставки каждой подписки, независимый жизненный цикл копии и выбор доступных записей по приоритету. Историческое имя Destination::replayFromStorage из замечания соответствует рассматриваемому пути восстановления, который в предоставленной редакции реализован методом Destination::replay. Создание legacy durable-подписки вызывает этот метод для её хранилища. Он сортирует записи по позиции хранения и передаёт восстановленные сообщения через retry в состояние доставки подписки. DeliveryState помещает сообщения в полосы приоритета, выбирает старшую доступную полосу и извлекает её первый элемент. Изменения реализации, API и архитектуры не требуются.
arch/0009-destination-claim-and-ownership.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8
У очереди и у каждой подписки собственное состояние доставки. Операция claim выбирает подходящую запись из доступных в порядке приоритета и атомарно отдаёт её одной сессии. Для выборки и снимка браузера используется одна упорядоченная видимость. Ожидание, сериализация, файловый I/O и уведомления потребителей выполняются вне критической секции выборки. Квитирование и повторная доставка применяются к конкретной копии записи.

Реестр durable связывает ключ подписки с назначением и переживает перезапуск. Публикация выбирает действующие подписки в точке публикации. У каждой выбранной подписки независимая копия с отдельным жизненным циклом. Временное назначение принадлежит соединению, а закрытое назначение сохраняет недействительность для ранее выданных ссылок.

## Rollback
Откатить изолированную реализацию, сохранив исходные свидетельства и принятые контракты.

## Entity inventory
| Сущность | Kind | Роль |
|---|---|---|
| DurableSubscriberTest.FollowUp45_f3 | test-suite | Отдельный критерий покрытия замечания 45/F3 |
| Session::createDurableConsumer | API | Существующий способ открытия legacy durable-подписки в тестах |
| Destination::createDurableConsumer | method | Создаёт хранилище legacy-подписки и вызывает восстановление |
| Destination::replay | method | Восстанавливает сообщения из хранилища подписки |
| Destination::retry | method | Передаёт восстановленное сообщение в доставку |
| DeliveryState | type | Собственное состояние доставки подписки с полосами приоритета |
| Message::jmsHeaders.priority | header | Определяет полосу и проверяемый порядок доставки |
| CurrentTestSuiteStorageDir | method | Изолирует каталог хранения тестового набора |

## Закреплённые источники
docs/reviews/45-priority-ordering.review.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:886-886

docs/reviews/45-priority-ordering.review.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:943-944

openspec/specs/jakarta-destinations/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:25-33

openspec/specs/jakarta-destinations/spec.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:47-51

server/src/routing/Destination.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:50-78

server/src/routing/Destination.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:92-98

server/src/routing/Destination.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:445-478

server/src/routing/Destination.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:567-586

server/src/routing/Destination.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:628-635

server/src/routing/Destination.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:728-732

server/src/routing/Destination.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:768-784

server/src/routing/Destination.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:89-95

server/src/routing/Destination.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:145-147

server/src/routing/Destination.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:182-195

tests/DurableSubscriberTest.cpp@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-352

tests/DurableSubscriberTest.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-25

tests/TestHelper.h@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8:1-29

## Остаточные риски
Общий с очередями метод восстановления сам по себе не подтверждает прохождение пути durable-подписки отдельным тестом. Переподключение без пересоздания Exchange также не подтверждает чтение хранилища. Проверка относится к legacy API из предоставленного набора тестов: она не меняет правила стандартных durable-подписок и пропуска non-persistent публикаций для отключённой legacy-подписки. Результаты запуска в предоставленных материалах отсутствуют; исходный PASS ещё должен быть подтверждён.

## Technical corrections 0.2
- Q1 repo:docs/reviews/45-priority-ordering.review.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#r9-судьба-прежних-findings-f1f7 — Источник фиксирует пробел покрытия durable replay; способ передачи priority поясняется реализацией, а не новым требованием. Доказательства реализации из переданных окон базы 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8: server/src/session/Producer.h:43–45,52–54 — при отсутствии setDefault обычный send сохраняет reliability/priority сообщения; server/src/session/Producer.cpp:50–67 — send передаёт defaults либо nullptr; server/src/session/Producer.cpp:99–108 — priority заменяется только при options. Следовательно, показанный в Q1 вызов producer->send(message) сохраняет заранее заданный message.jmsHeaders.priority, если defaults не установлены. Утверждение о неизбежной полосе 4 не подтверждается этими окнами. Это техническое пояснение существующего API, не изменение критерия и не утверждение о выполнении теста.
  Quote: "| **F3** | Durable subscriber replay path не покрыт priority-тестом | info | **ОСТАЁТСЯ**. Out-of-scope спеки 45 (она про dequeue ordering). `Destination::replayFromStorage` shared с queue-family, transitively covered. |"
