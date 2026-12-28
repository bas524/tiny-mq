# Допуск и проверки

## Autonomy Level
R2 в изолированной рабочей копии. Действия Git только по точному исходному пакету.

## Stop-conditions
Согласованы локальный снимок, состояние listener и физический размер ready-set. Не выдавать локальную возможность за полное выполнение REQ-73-6. Protected preparation и compile-safe red обязательны; новый scope/сущность/связь блокируют Producer.

## Scope
```json
{
  "target_files": [
    "server/src/transport/BrokerServer.h",
    "server/src/transport/BrokerServer.cpp",
    "server/src/routing/Exchange.h",
    "server/src/routing/Exchange.cpp",
    "server/src/routing/Destination.h",
    "server/src/routing/Destination.cpp"
  ]
}
```

Отдельная trusted preparation разрешает tests/OperatorSnapshotTest.cpp и CMakeLists.txt для регистрации защищённых тестов. Защищённый тест использует dependent requires/SFINAE: при отсутствии нового API baseline компилируется и выполняет явный failed assertion «operator snapshot API отсутствует»; skip/success запрещены. При наличии API исполняются все обязательные поведенческие сценарии, включая точные ненулевые значения и неизменность выдачи. До независимой критики source-каркас продукта не создаётся. Сохранить SHA базы, команду сборки, behavioral assertion и зелёный legacy control. После freeze Producer может менять только шесть source файлов, защищённые тесты/build и контракт — вне его scope. Runtime фиксирует точный SHA, ожидаемые signatures и red command в существующем журнале. Заранее фиксировать assertions чисел, не зеркалить внутренний алгоритм счётчика в тесте.

## Work
- [x] Сохранены прежние Owner business/architecture решения v0.2.
- [x] В полученном пакете закреплён исходным пакетом приоритет пустого имени перед отсутствующим Exchange.
- [ ] Trusted compile-safe preparation и настоящий red, независимая критика.
- [ ] Producer в шести source файлах.
- [ ] Независимые Review/Security/Conformance и обязательные cpp проверки.

## Evidence
Существующий журнал handoffs/current/82/: preflight.log, baseline-build.log, protected-red.log, tests.log, nfr.log. Тесты tests/OperatorSnapshotTest.cpp, все шесть OperatorSnapshotTest cases из дельты. Команды после разрешённого prepare --profile cpp: cmake --preset debug; cmake --build --preset debug --parallel; ./cmake-build-debug/tiny_mq --gtest_filter='OperatorSnapshotTest.*'; полный TEST_CMD и Release build по PROJECT.md. Сейчас это план, C++ не запускался.

Preflight local/mini-PC/CI сверяет существующий toolchain/Poco и baseline SHA, compile/link защищённой базы без новых зависимостей. CI и сетевые вызовы этим draft не запускаются. NFR: действующие бюджет +5% CPU time/op, mini-PC paired ABBA девять повторов на сторону, штатные 15 hot/delivery путей и отдельные сетевые свидетельства по принятой практике. Проверить отсутствие O(backlog) обхода и per-message allocations/I/O при snapshot; размер bands фиксирован. Тест under concurrent snapshot — функциональная проверка, стоимость конкуренции не объявляется бесплатной. Невалидный/шумный замер не pass; существующие budgets не меняются.

## Общие заголовки защищённой подготовки
В scope.local_fixture_files этой редакции общих заголовков нет; подготовка не вводит новых helper-заголовков вне точного исходного пакета.

## Results
```json
{"status": "draft", "code_head": "8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8", "evidence": []}
```

## Owner decisions
```json
[{"kind": "business", "status": "approved", "source": "handoffs/current/82/proposal-source.json", "subject": "Первый local-only read-only срез REQ-73-6; health lifecycle и ready-set occupancy."}, {"kind": "architecture", "status": "approved", "source": "handoffs/current/82/proposal-source.json", "subject": "Предложенные API, lock ordering, protected preparation и шесть producer source файлов."}]
```

## Рекомендации защищённой подготовке v0.2

REQ-82-1: проверить staged до запуска commit; preparation hook освободить до snapshot и ожидания завершения commit с ограниченным сроком и RAII cleanup. Hook не проверяет occupancy под удерживаемым registry lock; физически вставленные неопубликованные записи проверяются независимым анализом. Не менять физическую семантику ради прежнего TransactionAndDelay. Delay/retry проверять управляемыми часами и barriers; reservations остаются в bands, claimed исключаются. Expired: отдельно значение до receive и после штатного удаления, граница now >= expiration при expiration != 0 (Message.h:246–249), проверить epoch+9 и epoch+10 для TTL 10, а также expiration=0. Расширенные защищённые тесты уже подготовлены, включая повторный start после stop и завершение worker через injected clock. Bind failure при штатном порте 0 проверять независимым анализом BrokerServer.cpp:433–451; snapshot под удерживаемым hook не выполнять; край вставленных неопубликованных записей проверять анализом Session.cpp:399–424 и Destination.cpp:55–77. Эти два края не объявлять исполненными тестами. По сохранённой политике исходной карточки v0.2 проверить topic-only и temporary-only → nullopt, одноимённую permanent queue → её размер, непустое имя с дефисом/пробелом → обычный lookup, пустое → InvalidArgumentException. Сохранить privacy, отсутствие создания queue и неизменность выдачи, persistent/non-persistent и обычный send/commit.

TSan: обязательная независимая проверка Reviewer на локальном Mac с Apple Clang: сборка и анализ доступны внутри модельной песочницы без сети; исполнение Lifecycle с loopback выполняет доверенный контур проверок, без предоставления сети модели, в отдельной папке build; сборка с -fsanitize=thread -fno-omit-frame-pointer в compile/link flags, ENABLE_TESTS=ON и тем же pinned toolchain; исполнить tiny_mq --gtest_filter=OperatorSnapshotTest.ConcurrentSnapshot:OperatorSnapshotTest.Lifecycle. Сохранить полную команду конфигурации и лог в существующем evidence. Неподдерживаемый runtime TSan не означает pass; фактическое свидетельство TSan обязательно, ASan и обычный debug тест его не заменяют.

Stop-conditions REQ-82-1: inherited cpp-nfr обязателен, существующая методика сетевого baseline применима из-за изменения lifecycle transport; выполнить оба профиля по действующему gate. Нет результата — нет pass. Политика имён сохранена из согласованного пакета v0.2; новых решений Owner нет.

Отказ независимого review по REQ-82-1.PreparedOccupancy или REQ-82-1.SnapshotCostAndLocks блокирует приёмку. Исполняемые проверки и структурный review фиксируются раздельно в существующем журнале.

Приоритет пустого имени закреплён в полученном policy.scope_decision; принятие v0.2 само по себе этого порядка не доказывает.

Уточнения подготовки v0.7 находятся в design.md; новые выборы закрываются точным пакетом Owner до фиксации критериев. Имена change, ID требований и действующие права сохранены.
