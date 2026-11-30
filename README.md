# NFS 2015 GUI Foundation

**Internal ASI** — единственная целевая реализация GUI для NFS 2015 на текущем этапе. Модуль подключается к D3D11 в Steam-версии игры. Меню открывается по **Insert** после штатного запуска игры с установленным ASI. [Установка и проверенная конфигурация](docs/InternalIntegration.md)

**Test Host** — отдельный стенд для разработки и автоматизированных проверок. Он демонстрирует виджеты на странице **Main → General → UI Preview** и использует общий с ASI проход FrameGui на финальном back buffer. Стенду нужны среда выполнения Direct3D 11.1 и устройство уровня 11_0 или выше. [Графический проход FrameGui](docs/InternalFrame.md)

В **Main → Statistics** видна частота учтённых успешных `Present` основного swap chain. Измерение обновляется примерно раз в полсекунды, в том числе при закрытом меню. [Модуль FPS и его источники](docs/CMakeArchitecture.md#измерение-fps)

**External Overlay** заморожен. Его исходники сохранены в `tools/game_overlay`, а сборка доступна по явной опции CMake. Архитектуру, оптимизацию, тестирование и приёмку определяют требования Internal ASI и Test Host. [Архивный отчёт об оверлее](docs/GameIntegration.md)

## Статус исследований

[Проверка внутреннего ASI на Steam Build 10351394](docs/InternalIntegration.md) содержит результаты запуска, управления и рендеринга в `NFS16.exe`. [Исследование UASIL и FrameGui](docs/AsiLoaderEvaluation.md) сохраняет исходные результаты ETW, Process Monitor и прежних стендовых проверок. Stage01.md, Refinement.md, GameIntegration.md и InternalGuiEvaluation.md описывают предыдущие этапы.

Ссылки на `out/` и `ghidra/` в отчётах ведут к локальным материалам проверок.

## Сборка и запуск

Нужны Windows x64, MSVC с поддержкой C++20 и свежий Windows SDK. Профиль Visual Studio 2026 требует CMake с генератором `Visual Studio 18 2026`. Для Visual Studio 2022 достаточно CMake 3.24 с установленной нагрузкой **Desktop development with C++**.

~~~powershell
cmake --preset vs2026
cmake --build --preset release
cmake --install out/vs2026 --config Release --component internal_gui --prefix out/nfs-internal-release
~~~

Компонент `internal_gui` подготавливает ASI, шрифты и конфигурацию в отдельной папке. [Установка в игру через Ultimate ASI Loader](docs/InternalIntegration.md#сборка-и-установка)

### Test Host

После стандартной сборки запустите тесты и стенд.

~~~powershell
ctest --preset release
& '.\out\vs2026\runtime\Release\NFS2015GuiHost.exe'
~~~

Для VS 2022 замените конфигурационный профиль на `vs2022`, затем используйте `cmake --build out/vs2022 --config Release` и `ctest --test-dir out/vs2022 -C Release --output-on-failure`. Профиль `ninja` рассчитан на x64 Developer PowerShell с доступными `cl.exe` и `ninja.exe`.

[Граф CMake-целей и проверки архитектурных границ](docs/CMakeArchitecture.md)

Отдельная папка для запуска включает шрифты и уведомления о лицензиях.

~~~powershell
cmake --install out/vs2026 --config Release --prefix out/test-host
& '.\out\test-host\NFS2015GuiHost.exe'
~~~

### External Overlay

Опция `NFS_GUI_BUILD_EXTERNAL_OVERLAY` по умолчанию выключена. Для разовой сборки архивного оверлея используйте отдельный каталог.

~~~powershell
cmake --preset vs2026 -B out/external-overlay -DNFS_GUI_BUILD_EXTERNAL_OVERLAY=ON
cmake --build out/external-overlay --config Release --target nfs_game_overlay
~~~

`NFS2015Overlay.exe` появится в `out/external-overlay/runtime/Release`. Исследование дефектов WGC и других проблем этого оверлея приостановлено.

## Управление

- **Insert** открывает и закрывает меню. Удержание считается одним нажатием.
- Перетащите меню за область с тремя точками справа вверху. **Home** возвращает его в центр.
- **Alt+Enter** переключает окно Test Host между обычным и безрамочным режимами.
- **Tab** переводит фокус, стрелки управляют выбором, **Enter** подтверждает, **Escape** закрывает раскрытый список. Колесо прокручивает область настроек.
- Образцы цветов открывают редакторы. HEX принимает `RRGGBB` и `RRGGBBAA` с необязательным `#`. Параметр **Interface scale** применяет масштаб по завершении редактирования.

Настройки и `host.log` находятся в `%LOCALAPPDATA%\NFS2015Gui`. Параметр `--reset-settings` запускает хост с исходными настройками и записывает их при штатном выходе. `menu_key` в `settings.ini` принимает код Windows для Insert, End или F1–F11. `--warp` выбирает программный D3D11. `--no-blur` включает запасной полупрозрачный фон. `--contrast` показывает светлую тестовую сетку с текстом и движущейся границей.

## Воспроизведение проверок

`ctest` запускает проверки настроек, геометрии, анимаций, цветов и игрового ввода, а затем скрытый Test Host на реальном DX11 в обычном режиме и с запасным материалом. Захваченные кадры, журнал и `verification.txt` появляются в `out/vs2026/evidence/Release` при запуске Release. Для отдельного запуска проверки используйте каталог, предназначенный для её результатов.

~~~powershell
$guiHost = '.\out\vs2026\runtime\Release\NFS2015GuiHost.exe'
$qa = Start-Process $guiHost -ArgumentList '--verify', 'out\qa' -WindowStyle Hidden -Wait -PassThru
$qa.ExitCode
~~~

`--verify <папка> --soak 45 --record` запускает дополнительный 45-секундный прогон и сохраняет последовательность фактических кадров. `-DNFS_GUI_ANALYZE=ON` включает статический анализ MSVC для собственных исходников.

[Первая итерация Stage 01](docs/Stage01.md) · [Сторонние компоненты](THIRD_PARTY_NOTICES.md)
