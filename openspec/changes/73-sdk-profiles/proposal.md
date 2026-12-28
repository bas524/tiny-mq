# Четыре SDK и два протокола

Компонент: tiny-mq
Owner: Alexander B. Дата: 2026-12-28.

## Problem

Пока каждый клиент трактует типы и результаты операций самостоятельно, смена языка или транспорта может изменить поведение приложения.

## Outcome

C++, Java, Go и Python получают выбор STOMP 1.2 с operations-v1 либо Protobuf. Java покрывает весь Jakarta Messaging 3.1, SDK проверяются до HA.

## Constraints

Основание — [INT-01](../../../requirements/intents/INT-01-jakarta-messaging.md#ограничения). Это native draft для постановки конкретных изменений; он не даёт допуска к реализации. Сохраняются ADR-0001–0011, формат хранения, атомарность доставки, независимые проверки, защищённые критерии и порог горячего пути 5%. SDK с обоими протоколами предшествуют HA. Версии инструментов, SDK, платформ и новые архитектурные решения не назначаются этим черновиком за Owner.

## Success criteria

Каждое требование дельты имеет воспроизводимый сценарий и результат на закреплённой редакции. Все применимые шлюзы проходят независимо; отсутствующие проверки не заменяются обещанием или диагностикой. Результаты связаны с конкретными задачами и исполнениями.

## Cancellation criteria

Остановиться при изменении намерения, конфликте ADR, невозможности выполнить критерий в согласованной области или необходимости нового решения Owner. Сужение обязательного объёма требует решения и обновления источника.

## Expected effect

Разработчик выбирает протокол при подключении и заранее видит границы совместимости своей платформы.

## Backlog

[#52](https://github.com/bas524/tiny-mq/issues/52); [#53](https://github.com/bas524/tiny-mq/issues/53); [#49](https://github.com/bas524/tiny-mq/issues/49); [#50](https://github.com/bas524/tiny-mq/issues/50); [#51](https://github.com/bas524/tiny-mq/issues/51); [#54](https://github.com/bas524/tiny-mq/issues/54); [#55](https://github.com/bas524/tiny-mq/issues/55); [#56](https://github.com/bas524/tiny-mq/issues/56); [#57](https://github.com/bas524/tiny-mq/issues/57); [#58](https://github.com/bas524/tiny-mq/issues/58); [#59](https://github.com/bas524/tiny-mq/issues/59); [#60](https://github.com/bas524/tiny-mq/issues/60); [#61](https://github.com/bas524/tiny-mq/issues/61); [#62](https://github.com/bas524/tiny-mq/issues/62); [#63](https://github.com/bas524/tiny-mq/issues/63); [#64](https://github.com/bas524/tiny-mq/issues/64); [#65](https://github.com/bas524/tiny-mq/issues/65); [#66](https://github.com/bas524/tiny-mq/issues/66); [#67](https://github.com/bas524/tiny-mq/issues/67); [#68](https://github.com/bas524/tiny-mq/issues/68); [#69](https://github.com/bas524/tiny-mq/issues/69); [#70](https://github.com/bas524/tiny-mq/issues/70); [#71](https://github.com/bas524/tiny-mq/issues/71); [#91](https://github.com/bas524/tiny-mq/issues/91); [#92](https://github.com/bas524/tiny-mq/issues/92); [#93](https://github.com/bas524/tiny-mq/issues/93); [#94](https://github.com/bas524/tiny-mq/issues/94).
