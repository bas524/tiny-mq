# Объяснение изменения — 18 Освобождение ресурсов закрытой сессии

> **Это вход человеческого решения** (AEF, Стандарт 4), а не подтверждение корректности. Проверки уже
> сформировали свои результаты; здесь объясняется, что меняется в поведении и устройстве продукта,
> где был неочевидный выбор и что откатывается. Каждое утверждение имеет источник.
>
> Класс документа: **K4 — историческое знание** после приёмки; до приёмки — рабочий вход решения.

- **Спецификация-факт:** `openspec/specs/connection/spec.md:22` (`REQ-72-2`); исходная SDD —
  `docs/jms-spec/72-jakarta-delivery.md:151`
- **Адресат решения:** Owner спецификации Alexander B. (`openspec/changes/18-session-close-resources/proposal.md:64`)
- **Дельта:** `openspec/changes/18-session-close-resources/specs/connection/spec.md:18`
- **Отчёты проверок в пакете Native Runtime:**
  `handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md`,
  `handoffs/current/18/runtime-output/conformance/evidence.md`,
  `handoffs/current/18/runtime-output/security/security.md`,
  `handoffs/current/18/logs/20261215T125741Z-7uiyjvee/verification.json`
- **Координаты снимка:** зарегистрированные receipts привязаны к subject
  `a7cfa569fad89878ded12ec35839018d6f5a6c9b6da8c35301cbb9fada2faddc`; NFR-серия сравнивает
  `f0509cd1e4b7e127cef0894e60e04f9193ba4c8b` с `7f98ba5a50c3a294a5cc2c15a4eef49a32a20912`
  (`handoffs/current/18/logs/20261215T125741Z-7uiyjvee/verification.json:2`), а Reviewer фиксирует
  HEAD `8d7905a85397c13e17d04e3ea3dd19dee79f7264` плюс diff `Session.cpp`
  (`handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:5`)
- **Составлено:** `deepseek-flash`, 2026-12-15 — стадия объяснения, независима от агента-автора

## Состояние проверок на момент объяснения

Зарегистрированные receipts на subject `a7cfa569...` показывают:

- Reviewer — `passed` (`handoffs/current/18/runtime-output/check-c8e83ce9c40b4af8b879b02a00d2723e.json`,
  exit 0; 194/194 тестов в прогоне; отчёт
  `handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:3`).
- Conformance — два `passed` receipt после снятия инфраструктурного блокера
  (`handoffs/current/18/runtime-output/check-3e511213b252492ba5211f3f44dfae0c.json` и
  `handoffs/current/18/runtime-output/check-2727f61dd16b438798efbeda7fce7cd3.json`, оба exit 0,
  194/194). Более ранние попытки
  `handoffs/current/18/runtime-output/check-dbf23b3e34774dc5b6f730e646cc4c80.json` и
  `handoffs/current/18/runtime-output/check-a96a944589f8441cbc171857e50dbe21.json` завершились
  отказом среды: доступ к файлу скрипта и запрет loopback bind. В отчёте Conformance собственный
  Debug-прогон без loopback дал 182/194, а 12 wire-тестов были ограничены песочницей
  (`handoffs/current/18/runtime-output/conformance/evidence.md:10`).
- NFR — `passed` (`handoffs/current/18/runtime-output/check-788cb870e6ec41a2b7f071d32fc27c13.json`);
  в серии 15 штатных путей и 2 wire-профиля, все 17 со статусом `pass`, максимальный рост медианы CPU
  `+1.99%`, максимальный CPU CV `4.12%`
  (`handoffs/current/18/logs/20261215T125741Z-7uiyjvee/verification.json:6`,
  `:86`, `:136`, `:264`, `:280`; `handoffs/current/18/logs/20261215T125741Z-7uiyjvee/summary.json:2`).
- Security — вне области шлюза, `N/A` в отчёте
  (`handoffs/current/18/runtime-output/security/security.md:5`); зарегистрированный receipt — `passed`
  (`handoffs/current/18/runtime-output/check-0855273198e84fc2897ab221b8970d36.json`, exit 0).

## 1. Что изменится в поведении

| Что увидят иначе | Было (`f0509cd`) | Стало | Источник |
|---|---|---|---|
| Время жизни producer/consumer после явного `Session::close()` на открытом Connection | Закрытая сессия сохраняла собственные strong-ссылки на producer и consumer до разрушения Connection: `weak_ptr`, отпущенные приложением, оставались живы | К возврату или пробросу первой ошибки `Session::close()` сессия больше не владеет этими объектами: `weak_ptr` истекают. Внешние `shared_ptr` по-прежнему удерживают закрытые объекты, но новые операции через них отклоняются | `openspec/changes/18-session-close-resources/specs/connection/spec.md:18`; `:46`; `openspec/changes/18-session-close-resources/proposal.md:9`; тест `DeliveryContractTest.SessionCloseReleasesOwnedResources` (`tests/DeliveryContractTest.cpp:551`) |
| Память подготовленных отправок после закрытия транзакционной сессии | `TransactionBuffer::clear()` очищал элементы, но оставлял выделенную ёмкость массива staged sends у сессии | На ветви открытого Connection прежняя backing allocation освобождается до возврата `close()`. В живых `commit()`/`rollback()` буфер по-прежнему переиспользует ёмкость | `openspec/changes/18-session-close-resources/specs/connection/spec.md:58`; `server/src/session/Session.cpp:67`; `server/src/session/Session.cpp:84`; `server/src/session/TransactionBuffer.cpp:18`; Reviewer: `handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:38` |

**Что НЕ изменилось, хотя можно было ожидать:**

- Закрытие через `Connection::close()` сохраняет прежнее владение: consumer и захваченное listener состояние живы
  после `Connection::close()` и истекают при разрушении Connection
  (`openspec/changes/18-session-close-resources/specs/connection/spec.md:20`,
  `:50`; `server/src/session/Session.cpp:81`; `server/src/session/Connection.cpp:147`;
  тест `DeliveryContractTest.ConnectionCloseRetainsListenerOwnedResources`,
  `tests/DeliveryContractTest.cpp:585`).
- Объект `Session` остаётся у Connection: прежняя `Session&` сохраняет ID и режим, повторный `close()`
  идемпотентен, `createProducer` на закрытой сессии и поздний `setClientID` дают `IllegalStateException`
  (`openspec/changes/18-session-close-resources/specs/connection/spec.md:22`,
  `:46`; `server/src/session/Session.h:143`; `tests/DeliveryContractTest.cpp:572`).
- Сохраняются прежний порядок закрытия, первая ошибка, dispatch join, закрытие consumer с ожиданием
  принятого receive, очистка staged sends, возврат claims, отвязка producer и финализация consumer
  (`openspec/changes/18-session-close-resources/design.md:5`,
  `:20`; `server/src/session/Session.cpp:59`; `server/src/session/SessionDispatch.cpp:84`;
  `server/src/session/Consumer.cpp:331`).
- Публичные сигнатуры и поля `Session`, числовой wire handle и его квота, а также семантика
  `commit()`/`rollback()` не перестраивались
  (`openspec/changes/18-session-close-resources/design.md:74`;
  `:80`;
  `openspec/changes/18-session-close-resources/proposal.md:32`).

## 2. Что изменилось в устройстве

Новых ADR и новых публичных сущностей нет: изменены только локальные идентификаторы реализации
(`handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:80`). Изменение
уточняет владение внутри существующей границы `Connection::_sessions` и опирается на действующие
ADR-0005 и ADR-0006 (`arch/0005-session-threading-model.md:34`;
`arch/0006-destructors-must-not-throw.md:38`).

```mermaid
flowchart TB
  subgraph Before["Было: явный close при открытом Connection"]
    B1["Session владеет producer/consumer до ~Connection<br/>[сохранялось]"]
    B2["TransactionBuffer.clear() сохраняет capacity<br/>[сохранялось]"]
    B3["Session остаётся в Connection._sessions<br/>[не менялось]"]
    B1 --> B3
    B2 --> B3
  end
  subgraph After["Стало: явный close при открытом Connection"]
    A1["Барьеры close выполнены<br/>[сохранено]"] --> A2{"Выбор ветви под Connection::_mutex<br/>[новое]"}
    A2 -->|"Connection открыт"| A3["swap в локальные владельцы<br/>[новое]"]
    A2 -->|"Connection closing/closed или ~Session"| A4["Владение остаётся у Session<br/>[сохранено]"]
    A3 --> A5["_closed=true, оба мьютекса сняты<br/>[сохранено]"]
    A5 --> A6["Локальные владельцы уничтожены<br/>до возврата/первой ошибки [новое]"]
    A5 --> A7["Session остаётся в Connection._sessions<br/>[не менялось]"]
  end
```

- **Появилось:** локальные владельцы `producers`/`consumers`/`sends`, проверка
  `!owner._closing && !owner._closed` под `Connection::_mutex` и признак деструкторного пути
  `thread_local Session* destroyingSession` с RAII-восстановлением
  (`server/src/session/Session.cpp:18`; `:53`; `:78`; `server/src/session/Session.cpp:32`).
- **Изменило границу или зависимость:** явный `Session::close()` теперь кратко читает состояние
  жизненного цикла Connection под его мьютексом и может передать владение дочерними ресурсами
  локальным переменным закрывающего потока; сам `Session` продолжает жить в
  `Connection::_sessions` (`server/src/session/Connection.h:82`). Деструкторный путь намеренно не
  обращается к мьютексу Connection
  (`server/src/session/Session.cpp:78`; `server/src/session/Connection.cpp:30`;
  `server/src/session/Connection.h:83`).
- **Удалено из удержания на ветви открытого Connection:** удержание `Session::_producers`,
  `Session::_consumers` и backing allocation `TransactionBuffer::_sends` после завершения close;
  сами поля, классы и сигнатуры сохранены
  (`openspec/changes/18-session-close-resources/design.md:74`;
  `server/src/session/Session.h:143`).

## 3. Изменённый сценарий

```mermaid
sequenceDiagram
    autonumber
    participant T as Поток close()
    participant S as Session
    participant D as SessionDispatch
    participant C as Consumer
    participant K as Connection
    participant L as Локальные владельцы
    T->>S: close()
    Note over S: [сохранено] отказ из своего callback до изменения состояния
    S->>S: lock(_closeMutex); проверка _closed
    S->>D: shutdown() с join [сохранено]
    Note over S,D: [сохранено] ошибка shutdown выходит до финализации
    loop каждый consumer
        S->>C: close() с ожиданием receive [сохранено]
    end
    S->>S: TransactionBuffer.clear() [сохранено]
    S->>S: returnClaims() [сохранено]
    S->>S: отвязка producer [сохранено]
    S->>S: finishSession() всех consumer [сохранено]
    alt destroyingSession != this
        S->>K: lock Connection::_mutex
        alt Connection открыт
            S->>L: swap producers/consumers/sends [новое]
        else Connection closing или closed
            Note over S,K: [сохранено] владение остаётся у Session
        end
        S->>K: unlock
    else ~Session()
        Note over S: [сохранено] Connection::_mutex не берётся
    end
    S->>S: _closed=true; unlock(_closeMutex)
    S->>L: уничтожить отделённых владельцев [новое]
    Note over L: оба мьютекса сняты; возможен повторный close из деструктора capture
    S-->>T: вернуть или бросить первую сохранённую ошибку
```

Новый участок — условная передача владения после действующих барьеров: join listener/completion,
закрытие consumer с ожиданием принятого receive и снятие receive admission pins
(`openspec/changes/18-session-close-resources/design.md:5`;
`server/src/session/Consumer.cpp:331`; `:366`). Ветвь выбирается под `Connection::_mutex`, чтобы
гонка `Session::close()` и `Connection::close()` дала одно решение; `_closed` ставится под
`Session::_closeMutex`; отделённые объекты уничтожаются только после снятия обоих мьютексов и до
возврата или проброса первой ошибки (`openspec/changes/18-session-close-resources/design.md:40`;
`server/src/session/Session.cpp:78`; `:87`; `:92`). После начала уничтожения инициатор не обращается
к `this` или Connection, поэтому деструктор захвата listener может вызвать повторный close
в рамках ADR-0005 (`openspec/changes/18-session-close-resources/design.md:55`).

## 4. Связь с намерением

| Требование или сценарий | Чем закрыто | Чем подтверждено |
|---|---|---|
| `REQ-72-2`: явный `Session::close()` на открытом Connection прекращает владение producer/consumer и освобождает ёмкость staged sends | `server/src/session/Session.cpp:49`; ветвь открытого Connection — `:78`; swap — `:82`, `:83`; очистка staged sends — `:67`; передача ёмкости — `:84` | `DeliveryContractTest.SessionCloseReleasesOwnedResources` (`tests/DeliveryContractTest.cpp:551`); Conformance: `handoffs/current/18/runtime-output/conformance/evidence.md:19`; Reviewer: `handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:18` |
| `REQ-72-2 / ConnectionCloseRetainsListenerOwnedResources`: при `Connection::close()` владение и listener capture сохраняются до разрушения Connection | `server/src/session/Session.cpp:81`; `server/src/session/Connection.cpp:138` | `DeliveryContractTest.ConnectionCloseRetainsListenerOwnedResources` (`tests/DeliveryContractTest.cpp:585`); Conformance: `handoffs/current/18/runtime-output/conformance/evidence.md:20`; Reviewer: `handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:19` |
| `REQ-72-2 / SessionClose Releases Staged Send Capacity`: гарантированный release capacity, порядок, первая ошибка, границы мьютексов и деструкторный путь | `server/src/session/Session.cpp:53`; `:59`; `:78`; `:87`; `:92`; `server/src/session/TransactionBuffer.cpp:18`; `server/src/session/Consumer.cpp:331`; `server/src/session/Connection.cpp:30`; `server/src/session/Connection.h:82` | `manual` по `openspec/changes/18-session-close-resources/specs/connection/spec.md:56`; Reviewer: `handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:34`; Conformance: `handoffs/current/18/runtime-output/conformance/evidence.md:21` |
| `REQ-72-2 / SessionClose Hot Path Budget`: бюджеты CPU на mini-PC | Изменение затрагивает только `Session::close()` и `~Session()`, горячие операции не менялись (`handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:71`) | NFR: `handoffs/current/18/logs/20261215T125741Z-7uiyjvee/verification.json:6`; 17 путей `pass`, max CPU CV `4.12%` (`:86`), max delta `+1.99%` (`:136`), wire-профили `:264`, `:280` |
| Унаследованные `REQ-72-2/3/4/6`: lifecycle, listener, completion и локальная транзакция | Сохранённый порядок закрытия (`server/src/session/Session.cpp:59`; `server/src/session/Consumer.cpp:331`) | `DeliveryContractTest.ReceiveLifecycle`, `ListenerModeMatrix`, `AsyncSendBarriers`, `AtomicConsumeAndSend`; Conformance: `handoffs/current/18/runtime-output/conformance/evidence.md:18`, `:22`, `:23`, `:24`; `handoffs/current/18/runtime-output/conformance/evidence.md:28` |

Граница подтверждения: `SessionCloseReleasesOwnedResources` наблюдает producer/consumer и прежний
lifecycle, но не приватную ёмкость staged sends. Release capacity и снятие обоих мьютексов до
уничтожения отделённых объектов заданы как ручной критерий Reviewer, а не как целевая отказная
инъекция (`openspec/changes/18-session-close-resources/specs/connection/spec.md:56`;
`handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:34`).

## 5. Точки решения

| Развилка | Что выбрано | Кто решил | Источник |
|---|---|---|---|
| Где освобождать ресурсы закрытой сессии | Только при явном `Session::close()` на ещё открытом Connection; при `Connection::close()` и в `~Session()` сохраняется прежнее владение и порядок уничтожения | `Owner` (контракт M-18 v0.7) | `openspec/changes/18-session-close-resources/proposal.md:16`; `:22`; `openspec/changes/18-session-close-resources/design.md:33`; `server/src/session/Session.cpp:78`; `server/src/session/Connection.cpp:138` |
| В какой момент освобождать | После действующих барьеров close и до возврата или проброса первой сохранённой ошибки; остальные consumer, claims и producer обрабатываются даже после ошибки | дизайн M-18 | `openspec/changes/18-session-close-resources/design.md:5`; `:20`; `server/src/session/Session.cpp:59`; `:92`; `server/src/session/Consumer.cpp:331` |
| Как развести два вида close и повторный вход из деструктора capture | Выбор ветви под `Connection::_mutex`; отделение владельцев в локальные переменные; `_closed` под `Session::_closeMutex`; уничтожение после обоих unlock и без обращения к `this`/Connection | дизайн M-18; ADR-0005 | `openspec/changes/18-session-close-resources/design.md:40`; `:53`; `openspec/changes/18-session-close-resources/specs/connection/spec.md:60`; `server/src/session/Session.cpp:78`; `arch/0005-session-threading-model.md:34` |
| Как гарантировать освобождение ёмкости staged sends | `swap` с пустым временным вектором вместо недостаточного `shrink_to_fit()`; в живых `commit()`/`rollback()` ёмкость по-прежнему переиспользуется | дизайн M-18; Reviewer | `openspec/changes/18-session-close-resources/specs/connection/spec.md:58`; `server/src/session/Session.cpp:67`; `:84`; `server/src/session/TransactionBuffer.cpp:18`; `handoffs/current/18/runtime-output/reviewer/18-session-close-resources.review.md:38` |
| Как не брать мьютекс Connection из деструктора | Локальный `thread_local` признак с RAII-восстановлением; поля и сигнатуры `Session` не меняются; `~Session()` остаётся не бросающим | дизайн M-18; ADR-0006 | `openspec/changes/18-session-close-resources/design.md:66`; `:74`; `server/src/session/Session.cpp:18`; `:32`; `server/src/session/Connection.cpp:30`; `server/src/session/Connection.h:82`; `arch/0006-destructors-must-not-throw.md:38` |

Открытых `paused`-остановок с вопросом к Owner в переданных пакетах нет; зарегистрированы решения
Owner по business и architecture
(`handoffs/current/18/logs/owner-business-decision.json`,
`handoffs/current/18/logs/owner-architecture-decision.json`). Ожидания в
`handoffs/current/18/logs/implementation.json` и `handoffs/current/18/logs/after-reviewer.json`
имеют `wait_reason: environment`, а не вопрос по постановке.

## 6. Цена отката

- **Откатывается:** возврат `server/src/session/Session.cpp` к `f0509cd` возвращает прежнее удержание
  producer/consumer и ёмкости staged sends закрытой сессией до разрушения Connection
  (`openspec/changes/18-session-close-resources/design.md:85`;
  `openspec/changes/18-session-close-resources/proposal.md:9`). Защищённые тесты остаются в дереве,
  поэтому при откате снова воспроизводится их красный сценарий удержания
  (`openspec/changes/18-session-close-resources/tasks.md:18`).
- **Уже необратимо:** нет. Формат данных, wire-протокол, публичные сигнатуры и поля `Session` при
  откате совместимы; `vector<unique_ptr<Session>>` и стабильный `Session&` не перестраивались
  (`openspec/changes/18-session-close-resources/design.md:74`;
  `openspec/changes/18-session-close-resources/design.md:87`;
  `server/src/session/Session.h:143`).
- **Класс обратимости** (Стандарт 21): обратимое — изменение ограничено реализацией `Session.cpp` и не
  меняет хранимые данные или внешний контракт.

## 7. Демонстрация

Раздел опущен: в проекте не поднят эфемерный экземпляр продукта,
`DEMO_CMD — — (сетевого брокера нет)` (`PROJECT.md:81`). Поведение закрытия описано дельтой и
проверяется защищёнными тестами и ручным критерием Reviewer, а не пользовательским сценарием
«до и после».
