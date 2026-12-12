# M-15 — Предупреждения сборки на RISC-V

- **Класс** — сопровождение сборочной среды
- **Статус** — исправление проверено
- **Autonomy Level** — R2
- **Заведено** — 2026-12-12, сборка на Debian 12 riscv64
- **Owner** — Alexander B.

## Symptom

Сборка `4631be4` GCC 13 с LTO выдаёт девять `-Wmaybe-uninitialized` из
`<optional>` с указанием на `Selector.cpp:257`. Снятие фатальности этого
диагностического класса требуется в локальном runner.

## Spec ref

`REQ-70-5` в `openspec/specs/jakarta-message-contract/spec.md` сохраняет
трёхзначную семантику селектора. `PROJECT.md` задаёт сборку Clang/GCC с
`-Wall -Werror -Wextra -Wshadow`.

## Cause

GCC указывает на конверсию временного `Value` в `std::optional<Value>` при
явном null-свойстве.

## Done criteria

- Сохранена семантика явных null и отсутствующих свойств. Проходят
  `SelectorTest.*`, `MessageContractTest.PropertyAccessMatrix` и
  `MessageContractTest.SelectorGrammarMatrix`.
- Компиляция `Selector.cpp` и линковка `tiny_mq` на mini-PC с GCC 13, LTO
  и полным `-Werror` проходят без `-Wmaybe-uninitialized`.
- `MessageSelector` укладывается в бюджет +5% по CPU time/op при CPU CV ≤5%.

## Target files

- `server/src/Selector.cpp`

## Evidence

- `~/.local/share/tiny-mq-nfr/runs/20261212T113027Z-bdf369e0/main-build.log`
- Исходный отказ строгой линковки: `~/.local/share/tiny-mq-nfr/runs/20261212T093345Z-yql516f5/main-build.log`.
- Проверка исправления: `~/.local/share/tiny-mq-nfr/maintenance/m15-code.J1PTZVhK/`
  на mini-PC, сводка и сырые значения в `handoffs/current/riscv-nfr/m15-selector.json`
  основного checkout.

## Первый вариант

Прямое конструирование `Value` внутри `std::optional` устранило предупреждения
GCC 13. Бюджет производительности не подтверждён. В первоначальном замере
`MessageSelector` замедлился на 4,70%, в более длинном повторе — на 5,67%
при CPU CV 0,45% и 0,83%. GCC увеличил размер `propertyValue` с 778 до 1092
байт. Повтор сохранён в том же свидетельстве.

## Текущий вариант

После успешного `Poco::AnyCast` функция возвращает `Value` напрямую, сохраняя
порядок проверок типов, обработку null и результат для неподдерживаемого типа.

GCC 13/LTO с полным `-Werror` не выдал предупреждений при компиляции
`Selector.cpp` и линковке `tiny_mq`. Прошли 22 адресных и все 182 теста.
Независимый Reviewer DeepSeek Pro одобрил правку. `MessageSelector`
с девятью повторами при минимальном времени 3,6 с на повтор показал
423,8 → 400,4 нс/оп (-5,53%), CPU CV 0,55% и 0,30%.
Сырые значения, SHA сборок и итог проверки сохранены в
`handoffs/current/riscv-nfr/m15-selector.json`. Журналы проверок на mini-PC —
`~/.local/share/tiny-mq-nfr/maintenance/m15-code-v2.aDFbnZIw/`.
