# snowterm

Прозрачный Linux PTY-прокси на C++17, который запускает внутри себя пользовательский `$SHELL` и рисует поверх терминала снегопад с физикой накопления снежных шапок на верхних гранях текста.

## Возможности

- Прозрачная работа с `$SHELL` через `forkpty()` и `termios` (raw mode) с корректной обработкой `SIGWINCH`.
- Отслеживание содержимого экрана, цветов, курсора и Alternate Screen Buffer (`vim`, `htop`, `less`) через `libvterm` (снегопад автоматически скрывается в полноэкранных TUI-приложениях).
- Физика сугробов: 8 уровней накопления в ячейке (`▁▂▃▄▅▆▇█`), скругление краёв шапок при перепаде > 2 уровней, ограничение толщины (по умолчанию 12 уровней = 1.5 строки), медленное подтаивание и осыпание сугробов при потере текстовой опоры снизу (в том числе при скролле вверх).
- Человечек с лопатой внизу терминала: ищет и расчищает сугробы, подбрасывает снег в воздух и возмущается анимированными жестами с восклицаниями (особенно при обвале слоя снега сверху).
- Рендеринг 20 FPS через `poll()` (50 мс) с Synchronized Output (`\x1b[?2026h ... \x1b[?2026l`), дифференциальным обновлением ячеек и восстановлением позиции курсора.
- Гибкая настройка физики и внешнего вида через JSON-конфиг.

## Зависимости

### Arch Linux

```bash
sudo pacman -S base-devel cmake pkgconf libvterm nlohmann-json
```

### macOS (Apple Silicon M1+ / Intel)

```bash
brew install cmake pkg-config libvterm nlohmann-json
```

В родном `Terminal.app` автоматически включается 256-цветный режим (так как `Terminal.app` не поддерживает 24-bit TrueColor). В iTerm2 / Ghostty / Alacritty / Kitty / WezTerm используется полный TrueColor.

## Сборка и запуск

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/snowterm
```

Указать свой конфиг:

```bash
./build/snowterm --config ./config.json
```

Установка в систему (опционально):

```bash
sudo cmake --install build
```

## Поиск файла конфигурации

Если флаг `-c` / `--config` не указан, `snowterm` ищет конфиг по порядку:
1. `./config.json`
2. `$XDG_CONFIG_HOME/snowterm/config.json` (или `~/.config/snowterm/config.json`)
3. `/etc/snowterm/config.json`

Если файл не найден, используются встроенные параметры по умолчанию.
