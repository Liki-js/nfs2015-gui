# NFS 2015 GUI Foundation

**Internal ASI** — единственная целевая реализация GUI для NFS 2015 на текущем этапе. Модуль подключается к D3D11 в Steam-версии игры. Меню открывается по **Insert** после штатного запуска игры с установленным ASI. [Установка и проверенная конфигурация](docs/InternalIntegration.md)

**Test Host** — отдельный стенд для разработки и автоматизированных проверок. Он демонстрирует виджеты на странице **Main → General → UI Preview** и использует общий с ASI проход FrameGui на финальном back buffer. Стенду нужны среда выполнения Direct3D 11.1 и устройство уровня 11_0 или выше. [Графический проход FrameGui](docs/InternalFrame.md)

В **Main → Statistics** видна частота учтённых успешных `Present` основного swap chain. Измерение обновляется примерно раз в полсекунды, в том числе при закрытом меню. [Модуль FPS и его источники](docs/CMakeArchitecture.md#измерение-fps)

**External Overlay** заморожен. Его исходники сохранены в `tools/game_overlay`, а сборка доступна по явной опции CMake. Архитектуру, оптимизацию, тестирование и приёмку определяют требования Internal ASI и Test Host. [Архивный отчёт об оверлее](docs/GameIntegration.md)

## Статус исследований

[Проверка внутреннего ASI на Steam Build 10351394](docs/InternalIntegration.md) содержит результаты запуска, управления и рендеринга в `NFS16.exe`. [Исследование UASIL и FrameGui](docs/AsiLoaderEvaluation.md) сохраняет исходные результаты ETW, Process Monitor и прежних стендовых проверок. Stage01.md, Refinement.md, GameIntegration.md и InternalGuiEvaluation.md описывают предыдущие этапы.

Результаты проверки адаптивного масштаба, ограничения тестирования и разбор чтения INI в MSIX зафиксированы в отчёте. [Приёмка Upgrade 6.5](docs/Upgrade65Acceptance.md)

Ссылки на `out/` и `ghidra/` в отчётах ведут к локальным материалам проверок.

## Сборка и запуск

Откройте x64 Developer PowerShell для Visual Studio 2026 с нагрузкой **Desktop development with C++**. Сборка использует стабильный режим C++23 (`/std:c++23`). Зафиксированная среда использует Build Tools **18.12.1**, MSVC **14.52.37029** (v145), Windows SDK **10.0.28000.2957**, CMake **4.5.1** и Ninja **1.13.2**. В Developer Shell SDK выбирается по каталогу `10.0.28000.0`, а MSVC по каталогу `14.52.37025`. [Версии и источники пакетов](cmake/WindowsToolchain.json)

~~~powershell
cmake --preset ninja
cmake --build --preset release
cmake --install out/ninja --config Release --component internal_gui --prefix out/nfs-internal-release
~~~

Компонент `internal_gui` подготавливает ASI, шрифты и конфигурацию в отдельной папке. [Установка в игру через Ultimate ASI Loader](docs/InternalIntegration.md#сборка-и-установка)

Для проекта MSBuild используйте `cmake --preset vs2026`, затем `cmake --build out/vs2026-v145 --config Release` и `ctest --test-dir out/vs2026-v145 -C Release --output-on-failure`.

### Test Host

После стандартной сборки запустите тесты и стенд.

~~~powershell
ctest --preset release
& '.\out\ninja\runtime\Release\NFS2015GuiHost.exe'
~~~

[Граф CMake-целей и проверки архитектурных границ](docs/CMakeArchitecture.md)

Отдельная папка для запуска включает шрифты и уведомления о лицензиях.

~~~powershell
cmake --install out/ninja --config Release --prefix out/test-host
& '.\out\test-host\NFS2015GuiHost.exe'
~~~

### External Overlay

Опция `NFS_GUI_BUILD_EXTERNAL_OVERLAY` по умолчанию выключена. Для разовой сборки архивного оверлея используйте отдельный каталог.

~~~powershell
cmake --preset ninja -B out/external-overlay -DNFS_GUI_BUILD_EXTERNAL_OVERLAY=ON
cmake --build out/external-overlay --config Release --target nfs_game_overlay
~~~

`NFS2015Overlay.exe` появится в `out/external-overlay/runtime/Release`. Исследование дефектов WGC и других проблем этого оверлея приостановлено.

## Управление

- **Insert** открывает и закрывает меню. Удержание считается одним нажатием.
- Перетащите меню за область с тремя точками справа вверху. **Home** возвращает его в центр.
- **Alt+Enter** переключает окно Test Host между обычным и безрамочным режимами.
- **Tab** переводит фокус, стрелки управляют выбором, **Enter** подтверждает, **Escape** закрывает раскрытый список. Колесо прокручивает область настроек.
- Образцы цветов открывают редакторы. HEX принимает `RRGGBB` и `RRGGBBAA` с необязательным `#`. Меню ASI и Test Host масштабируется по высоте кадра с эталоном 1080p. **Interface scale** задаёт множитель от 85% до 150% и применяется по завершении редактирования. В маленьком окне фактический размер ограничивается доступной областью.

Настройки и `host.log` находятся в `%LOCALAPPDATA%\NFS2015Gui`. Параметр `--reset-settings` запускает хост с исходными настройками и записывает их при штатном выходе. `menu_key` в `settings.ini` принимает код Windows для Insert, End или F1–F11. `--warp` выбирает программный D3D11. `--no-blur` включает запасной полупрозрачный фон. `--contrast` показывает светлую тестовую сетку с текстом и движущейся границей.

## Воспроизведение проверок

`ctest` запускает проверки настроек, геометрии, анимаций, цветов и игрового ввода, а затем скрытый Test Host на реальном DX11 в обычном режиме и с запасным материалом. Захваченные кадры, журнал и `verification.txt` появляются в `out/ninja/evidence/Release` при запуске Release. Для отдельного запуска проверки используйте каталог, предназначенный для её результатов.

~~~powershell
$guiHost = '.\out\ninja\runtime\Release\NFS2015GuiHost.exe'
$qa = Start-Process $guiHost -ArgumentList '--verify', 'out\qa' -WindowStyle Hidden -Wait -PassThru
$qa.ExitCode
~~~

`--verify <папка> --soak 45 --record` запускает дополнительный 45-секундный прогон и сохраняет последовательность фактических кадров. `-DNFS_GUI_ANALYZE=ON` включает статический анализ MSVC для собственных исходников.

### Длительные проверки Test Host

Запускайте замеры по одному из Release. Каждый запуск получает отдельную папку с результатами и использует исходные настройки стенда.

~~~powershell
$guiHost = '.\out\ninja\runtime\Release\NFS2015GuiHost.exe'
$benchmark = Start-Process $guiHost -ArgumentList '--benchmark', 'out\qa-benchmark', '1536' -WindowStyle Hidden -Wait -PassThru
$benchmark.ExitCode
$soak = Start-Process $guiHost -ArgumentList '--recovery-soak', 'out\qa-recovery', '600' -WindowStyle Hidden -Wait -PassThru
$soak.ExitCode
~~~

- `--benchmark` принимает от 1 до 3000 кадров на профиль. После числа кадров можно указать ширину и высоту буфера, по умолчанию 1280×800. `benchmark.txt` содержит перцентили, а `frames.csv` — время CPU и GPU, состояние GPU-замера и объём графической работы по каждому кадру. Замер выполняется без Present. Неполные GPU-данные приводят к ненулевому коду выхода с причинами в CSV.
- `--verify-scaling <папка>` проверяет матрицу разрешений до 5K, DPI и масштаба. Стенд записывает размеры атласа шрифтов в `atlas.csv` и сохраняет кадры компактного режима и размытия.
- `--recovery-soak` принимает от 5 до 1800 секунд. Стенд выполняет Present, меняет размеры и режимы меню, периодически пересоздаёт DX11-устройство и ImGui-контекст. Нужен отладочный слой D3D11. `recovery-soak.txt` сохраняет результат каждой проверки освобождения ресурсов и периодические замеры памяти.

[Первая итерация Stage 01](docs/Stage01.md) · [Сторонние компоненты](THIRD_PARTY_NOTICES.md)
