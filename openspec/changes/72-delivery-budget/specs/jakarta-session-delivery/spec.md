## ADDED Requirements

### Requirement: Бюджет горячего пути доставки

Изменённые ack, storage и delivery paths SHALL уложиться в +5% медианного CPU time/op
при сравнении RelWithDebInfo сборок main и merge-кандидата на одном выделенном mini-PC.
Блокирующая парная проверка сохраняет действующие три сравнения SDD 71 и охватывает
ClientAck_Persistent_RoundTrip, ClientAck_Batch_NonPersistent,
Transacted_NonPersistent_RoundTrip, Transacted_Persistent_RoundTrip,
Transacted_Batch_NonPersistent и Transacted_Batch_Persistent. Подбираются одинаковые
benchmark registrations и единицы для базы и кандидата, включая CPU storage workers
для путей с persistent I/O. ABBA использует девять повторов на вариант в двух заходах.
Максимальный допустимый CPU CV — 5%. Серия выше порога повторяется один раз и затем
даёт отрицательный результат, если нестабильность сохраняется. Отдельно публикуются
real time/op и профили новых путей listener, async, journal replay и DLQ, если старый
бинарник не имеет сопоставимого benchmark. Они не подменяют проверки регрессии
существующих путей. Методика соответствует nfr-gate и benchmarks/baseline.md.

ID: `REQ-72-9`
Источник: repo:tasks/UNIFIED-PLAN.md@27f35977fb299e736d6b46745bb8c0edc532d287#сквозные-требования-на-всех-майлстонах

#### Scenario: HotPathBudget

- **WHEN** рецензент повторяет сопоставимые бенчмарки на одной машине с main и веткой.
- **THEN** журнал содержит медианы по каждому режиму и показывает соблюдение порога.
- Test: `NfrGateTest.DeliveryHotPathBudget`
