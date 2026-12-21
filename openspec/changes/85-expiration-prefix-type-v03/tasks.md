# Проверки и допуск

## Autonomy Level
R2 только по отдельно проверенному исходному поручению; сформированный вход не предоставляет полномочий на Git, модели или приёмку.

## Stop-conditions
Нельзя менять требования, решения ADR, область записи или бюджеты. Обязательны новая независимая критика, защищённый RED, независимое ревью, cpp, сетевые проверки и НФТ. Приёмка, архивирование, слияние и выпуск запрещены.

## Scope
```json
{"target_files": ["server/src/storage/ConcurrentLinearStorage.cpp"]}
```
Только защищённая подготовка: tests/ExpirationTest.cpp; автор не может менять защищённые тесты.

## Work
- [ ] Независимая критика и защищённый RED
- [ ] Реализация в объявленной области
- [ ] Независимое ревью, обязательные проверки и готовый PR

## Evidence
Действующий журнал handoffs/current/85/; сохранить точную базу 8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8, исполнения ролей, исходную проверку, полный cpp-набор, сеть, НФТ и CI. Защищённый критерий: ExpirationTest.UnknownRecordTypeIsPreserved в tests/ExpirationTest.cpp.

## Results
```json
{"status": "draft", "code_head": "8f7900a1f50ad7b0f37f6f2c2fb9b97d2cedfaa8", "evidence": []}
```

## Owner decisions
```json
[]
```
