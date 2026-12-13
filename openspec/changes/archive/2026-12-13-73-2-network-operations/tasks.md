# План REQ-73-2

## Autonomy Level

R2 для подготовки и реализации после утверждения текущего снимка. Owner
на R1 согласует wire-контракт и границы Scope, утверждает подготовку
защищённых тестов, результат и архивирование.

## Stop-conditions

Автор начинает после независимой критики, согласования [ADR-0011](../../../../arch/0011-stomp-operations-profile.md)
и зафиксированного [поведенческого red](#подготовка-поведенческого-red).
В согласование входят [байтовая таблица](design.md#байтовая-таблица-operations-v1),
пределы исполнения, предлагаемые дополнения ядра и граница подготовки. При расширении Scope остановить редактирование и согласовать
новый список целевых файлов. Изменение внешних гарантий REQ-73-1,
режима хранилища или модели идентификации требует пересмотра постановки.
Для горячих путей Consumer и Destination обязателен действующий
`cpp-nfr` по критерию
[DeliveryHotPathBudget](specs/jakarta-broker-transport/spec.md#scenario-deliveryhotpathbudget).
Для нового сетевого пути обязателен WireOperationsBaseline на точном
кандидате. Результаты и команда WireOperationsProfile сохраняются по
правилам Evidence. Owner принимает первый сетевой baseline отдельно.

## Evidence

Связать дельту с REQ-73-2 и сохранять результаты `WireContractTest`,
защищённый red, байтовые fixtures TMQ1, сценарии с обрывом до и после решения commit,
проверку возврата worker и режима сетевого ACK,
сверку с REQ-73-1, результаты независимого Reviewer, Conformance,
Security и актуальные замеры профиля C++. Reviewer связывает с SHA
кандидата места вызова nextOperationsId и подтверждает, что исчерпание
отображается в limit до создания handle или claim. Доказательство
строится на сырых логах с SHA исходников и окружением выполнения.

## Scope

```json
[
  "server/src/BrokerServer.cpp",
  "server/src/BrokerServer.h",
  "server/src/WireConnection.h",
  "server/src/StompConnection.cpp",
  "server/src/StompConnection.h",
  "server/src/StompCodec.cpp",
  "server/src/StompCodec.h",
  "server/src/Consumer.cpp",
  "server/src/Consumer.h",
  "server/src/Destination.cpp",
  "server/src/Destination.h",
  "server/src/QueueBrowser.cpp",
  "server/src/QueueBrowser.h"
]
```

Предлагаемый `target_files` автора указан в Scope. Транспорт меняется
в BrokerServer, WireConnection и STOMP. Дополнения ядра нужны для проверки
размера до сетевого claim и ограниченного снимка без claim. Они сохраняют
поведение существующих локальных методов и входят в согласование v0.15.
Отдельная стадия подготовки критериев пишет только
`tests/WireContractTest.cpp`. DocWriter
обновляет `docs/client-guide.md` для сетевых операций. Сборка и манифест
зависимостей остаются вне области автора.

### Подготовка поведенческого red

1. После согласования снимка доверенная подготовительная стадия в
   изолированной копии вносит [точные объявления и каркас](design.md#исполняемые-точки-проверки)
   в четыре файла из Scope: `BrokerServer.h/.cpp` и
   `StompConnection.h/.cpp`. Существующие способы создания брокера и
   регистрации тестов сохраняются. Каркас связывается с настоящим
   loopback и сохраняет REQ-73-1. Подготовительная база компилируется,
   выдаёт контролируемое состояние неподдержанного профиля и содержит
   определения тестовых API для линковки. Прикладные операции реализует
   следующая стадия.
2. Отдельный агент критериев добавляет сценарии в уже зарегистрированный
   `tests/WireContractTest.cpp`. Он использует точные объявления
   контрольных точек и проверяет wire-контракт на реальных соединениях.
   Удержание worker снимается даже при провале. Для исчерпания u64 тест
   вызывает тот же аллокатор на локальном счётчике. Журнал, существующие
   тесты REQ-73-1, сборочные настройки и production файлы на этой стадии
   сохраняются.
3. Доверенный прогон собирает Debug, сверяет имена сценариев через
   `--gtest_list_tests`, затем исполняет `--gtest_filter='WireContractTest.*'`.
   Оба сценария REQ-73-1 проходят. Новые wire-сценарии на каркасе
   завершаются наблюдаемым отказом: например, брокер возвращает
   `ERROR capability` вместо согласования `operations-v1`. Это
   свидетельство отсутствия профиля, а проверка внутренних переходов
   завершается на реализованном кандидате. Лог содержит вывод тестов с
   конкретным ответом, команду и SHA базы. Ошибку сборки, линковки,
   регистрации теста, тайм-аут фикстуры или отказ loopback исправляют
   до фиксации red.
4. Зафиксированный SHA с каркасом и защищёнными тестами становится
   базой реализации. Native Runtime закрепляет эту базу и допуск
   автора по действующей процедуре. Каркас и тесты не подкладываются в
   checkpoint, который закрепил более ранний HEAD. Автор реализует
   поведение в Scope, сохраняя защищённый файл тестов и точные
   объявления подготовленных точек.

## Work

- [x] Согласовать v0.15 и ADR-0011, включая границу подготовки, режимы ACK и Scope.
- [x] Подготовить каркас, независимо зафиксировать защищённые тесты и записать поведенческий red.
- [x] Выполнить первый проход: две сетевые сессии, SEND/RECEIVE/ACK_SESSION в client, SEND/RECEIVE/COMMIT в transacted и инъекция потери ответа.
- [x] Закрыть остальную матрицу: receive, варианты подписок, selector, browse, rollback, очистка объектов.
- [x] Проверить совместимость с REQ-73-1, выполнить независимые шлюзы и обновить руководство клиента.

## Results

```json
{"status":"verified","code_head":"78aae7195b99aef3aaa4fa7738db7cdc276398c4","evidence":["benchmarks/baseline.md","docs/client-guide.md","handoffs/current/73/logs/owner-acceptance.json"]}
```

## Owner decisions

```json
[{"kind":"architecture","status":"approved","source":"handoffs/current/73-2/owner-v05.json","subject":"Два решения v0.5: обычный RECEIPT и отдельный MESSAGE, один допуск на TCP и busy; полный снимок v0.15 подлежит отдельному согласованию."},{"kind":"architecture","status":"approved","source":"handoffs/current/73-2/owner-approval-v015.json","subject":"Owner согласовал REQ-73-2 v0.15 (626c55d767977465bb3ab9830405c8f5bd03d1ef0155f6e4771badb39301ad18), ADR-0011 и отдельную подготовку каркаса, защищённых тестов и поведенческого red."},{"kind":"acceptance","status":"approved","source":"handoffs/current/73/logs/owner-acceptance.json","subject":"Owner принял REQ-73-2 v0.15 12.12.2026. Проверенный снимок 17a33e9a97df7d5a9a6cf4bb26721d012db63f2944d590130c05e0fba613372b."},{"kind":"acceptance","status":"approved","source":"benchmarks/baseline.md","subject":"Owner отдельно принял первый WireOperationsProfile для REQ-73-2 12.12.2026, замер 20261212T165639Z-da9diaji."},{"kind":"archive","status":"approved","source":"openspec/changes/archive/2026-12-13-73-2-network-operations/acceptance.md","subject":"Owner подтвердил архивирование принятого REQ-73-2 13.12.2026."}]
```
