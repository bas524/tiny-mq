# Локальный снимок оператора — v0.7

Owner: Александр Бычук

Компонент: tiny-mq

## Problem
Источник: repo:docs/jms-spec/73-jakarta-broker-transport.md@8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8#REQ-73-6

Оператору в том же процессе нужен health и ready backlog обычной постоянной очереди без чтения сообщений. REQ-82-1 уточняет первый локальный read-only срез REQ-73-6 на базе 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8. REQ-73-6 целиком остаётся открытым. Источник администрирования — docs/jms-spec/43-admin-introspection.md; его удалённый сервис и manage ACL здесь не реализуются: локальный доступ к объекту брокера принадлежит доверенному коду процесса. Локальная граница согласована.

## Outcome

Локальный C++ код получает состояние listener lifecycle и число записей ready-set именованной обычной постоянной очереди. Метод не создаёт очередь, не извлекает/квитирует сообщения, не меняет delivery attempts и не раскрывает headers/body/identity.

## Constraints

Нет remote admin, mutation, новых зависимостей, TLS, SDK и зависимости от неслитых изменений. Стандартный Poco exception style. ADR-0004: introspection остаётся брокерным входом и не заставляет ядро зависеть от transport. ADR-0009: ready-set и claim имеют общую синхронизацию конкретной очереди. ADR-0010: снимок не меняет commit/recovery и не обещает общей атомарности нескольких очередей. Existing main и wire не меняются.

## Success criteria

REQ-82-1 проходит защищённые сценарии, независимые cpp проверки и действующий NFR gate. До Producer требуется компилируемый поведенческий red и SHA подготовленной базы.

## Cancellation criteria

Owner пересматривает срез при необходимости remote transport, authentication, глобального атомарного снимка, подсчёта данных тела, сканирования хранилища либо расширения файлов.

## Expected effect

Оператор отличает lifecycle остановленного/работающего broker listener и наблюдает ready-set backlog без вмешательства в доставку. Снимок не является liveness probe ядра или проверкой доступности диска.

## Сохранённая политика исходного пакета v0.2
Точный lookup permanent queue без нового синтаксического ограничения непустого имени; topic-only/temporary-only → nullopt, пустое имя → InvalidArgumentException. Это ранее согласованная политика пакета v0.2, а не новый вопрос Owner. Редакция v0.7 не расширяет её.

## Закреплённое условие полученного пакета
Условие полученного пакета policy.scope_decision: валидация пустого имени предшествует проверке наличия Exchange, поэтому совместный неверный вход даёт Poco::InvalidArgumentException. Прежнее согласование v0.2 этого порядка не утверждало. Источник: handoffs/maintenance/m25/series/82/decision.json, policy.scope_decision; это сохранённый вход пакета, не новое решение.
