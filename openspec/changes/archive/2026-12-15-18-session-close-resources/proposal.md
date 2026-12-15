# M-18 — Освобождение ресурсов закрытой сессии

Компонент: tiny-mq

Редакция 0.5.

## Problem

На базе `f0509cd` закрытая сессия удерживает свои ссылки на producer и
consumer до разрушения соединения. Вектор подготовленных отправок сохраняет
выделенную ёмкость после очистки. Источники: `Session.cpp:39–65`,
`TransactionBuffer.cpp:18–24`. Закрытие сессии закреплено как часть
[семантики REQ-72-2](../../../specs/connection/spec.md#requirement-синхронное-получение-и-lifecycle)
в `f0509cd`. [REQ-72-3/4/6](../../../specs/jakarta-session-delivery/spec.md)
задают унаследованные барьеры listener и completion и исход локальной
транзакции. В обсуждении M-18 от 15.12.2026 Owner согласовал
узкую область release после анализа повторного close из деструктора
захвата listener. Реализация ограничена `Session.cpp`.

## Outcome

Owner согласовал освобождение принадлежащих сессии ссылок на закрытые
producer/consumer и ёмкости staged sends только после действующих
барьеров `Session::close()` на ещё открытом Connection. Отделённые
объекты уничтожаются после снятия обоих мьютексов, до возврата инициирующего
close или проброса его первой ошибки. Если Connection уже закрывается,
сохраняются прежние владение и порядок уничтожения. Объект `Session`
продолжает жить у Connection, прежняя `Session&` сохраняет поведение.

## Constraints

Сохраняются `vector<unique_ptr<Session>>`, фактические гарантии
после close, первая ошибка, закрытие listeners/completion, разрешение
claims и транзакций, правила ClientID и границы wire handle. Модель потоков закреплена [ADR-0005](../../../../arch/0005-session-threading-model.md).
Сохраняются действующие разрешённые конкурентные вызовы и барьеры.
Освобождение относится к владению ресурсами закрытой сессии.

## Success criteria

Защищённый `DeliveryContractTest.SessionCloseReleasesOwnedResources`
сначала воспроизводит удержание producer/consumer и после реализации
проходит для обоих режимов доставки.
`DeliveryContractTest.ConnectionCloseRetainsListenerOwnedResources`
подтверждает прежний срок владения при закрытии Connection. Reviewer
подтверждает release ёмкости и снятие обоих мьютексов до запуска
деструктора захвата listener по [ручному критерию](specs/connection/spec.md#scenario-sessionclose-releases-staged-send-capacity).
Проходят действующие тесты lifecycle, транзакций и wire, обычный CI и
[профильный NFR на mini-PC](specs/connection/spec.md#scenario-sessionclose-hot-path-budget).

## Cancellation criteria

Остановить и согласовать изменение области, если нельзя освободить
указанное состояние в `Session.cpp` либо нужны новые правила жизненного
цикла, конкурентности, публичного API или сетевого протокола.

## Expected effect

Явное закрытие сессии на открытом Connection освобождает
принадлежавшие ей ресурсы, сохраняя стабильную ссылку и состоявшийся
исход операции.

## Owner

Owner: Alexander B.

Назначенный инженер. Решение Native Runtime для этого комплекта ожидается.
