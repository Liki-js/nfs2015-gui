# NFS 2015 GUI Foundation

Проект в разработке.

Stage 01 содержит общий C++20 GUI-модуль и самостоятельный Win32 / Direct3D 11 Test Host. Страница **Main → General → UI Preview** демонстрирует виджеты, тему и настоящее размытие сцены на GPU.

Текущая сборка `0.1.1` включает [внутриигровой ASI для Steam-версии](docs/InternalIntegration.md), [вторую итерацию GUI](docs/Refinement.md) и [внешний оверлей](docs/GameIntegration.md). Внутреннее меню открывается по **Insert** после штатного запуска NFS с установленным ASI.

Для установки Steam `1262540`, Build ID `10351394`, подтверждены `NFS16.exe` x64 и загруженные `d3d11.dll` и `dxgi.dll`. Оверлей работает в отдельном процессе Windows. Test Host использует среду выполнения Direct3D 11.1 и устройство уровня 11_0 или выше.

Test Host вызывает внутрикадровый проход GUI на финальном back buffer. [Порядок вызовов, границы подключения к NFS и сравнение версий стенда](docs/InternalFrame.md)

## Статус исследований

[Проверка внутреннего ASI на Steam Build 10351394](docs/InternalIntegration.md) содержит результаты запуска, управления и рендеринга в `NFS16.exe`. [Исследование UASIL и FrameGui](docs/AsiLoaderEvaluation.md) сохраняет исходные результаты ETW, Process Monitor и прежних стендовых проверок. Stage01.md, Refinement.md, GameIntegration.md и InternalGuiEvaluation.md описывают предыдущие этапы.

Ссылки на `out/` и `ghidra/` в отчётах ведут к локальным материалам проверок.

## Сборка и запуск

Нужны Windows x64, MSVC с поддержкой C++20 и свежий Windows SDK. Профиль Visual Studio 2026 требует CMake с генератором `Visual Studio 18 2026`. Для Visual Studio 2022 достаточно CMake 3.24 с установленной нагрузкой **Desktop development with C++**.

~~~powershell
cmake --preset vs2026
cmake --build --preset debug
cmake --build --preset release
ctest --preset debug
ctest --preset release
& '.\out\vs2026\runtime\Release\NFS2015GuiHost.exe'
~~~

Для VS 2022 замените конфигурационный профиль на `vs2022`, затем используйте `cmake --build out/vs2022 --config Release` и `ctest --test-dir out/vs2022 -C Release --output-on-failure`. Профиль `ninja` рассчитан на x64 Developer PowerShell с доступными `cl.exe` и `ninja.exe`.

Отдельная папка для запуска включает шрифты и уведомления о лицензиях.

~~~powershell
cmake --install out/vs2026 --config Release --prefix out/stage01-refined
& '.\out\stage01-refined\NFS2015GuiHost.exe'
~~~

## Управление

- **Insert** открывает и закрывает меню. Удержание считается одним нажатием.
- Перетащите меню за область с тремя точками справа вверху. **Home** возвращает его в центр.
- **Alt+Enter** переключает окно Test Host между обычным и безрамочным режимами.
- **Tab** переводит фокус, стрелки управляют выбором, **Enter** подтверждает, **Escape** закрывает раскрытый список. Колесо прокручивает область настроек.
- Образцы цветов открывают редакторы. HEX принимает `RRGGBB` и `RRGGBBAA` с необязательным `#`. Параметр **Interface scale** применяет масштаб по завершении редактирования.

Настройки и `host.log` находятся в `%LOCALAPPDATA%\NFS2015Gui`. Параметр `--reset-settings` запускает хост с исходными настройками и записывает их при штатном выходе. `menu_key` в `settings.ini` принимает код Windows для Insert, End или F1–F11. `--warp` выбирает программный D3D11. `--no-blur` включает запасной полупрозрачный фон. `--contrast` показывает светлую тестовую сетку с текстом и движущейся границей.

## Воспроизведение проверок

`ctest` запускает проверки настроек, геометрии, анимаций и цветов, а затем скрытый Test Host на реальном DX11 в обычном режиме и с запасным материалом. Захваченные кадры, журнал и `verification.txt` появляются в `out/vs2026/evidence/Debug` или `out/vs2026/evidence/Release`. Для отдельного запуска проверки используйте каталог, предназначенный для её результатов.

~~~powershell
$guiHost = '.\out\vs2026\runtime\Release\NFS2015GuiHost.exe'
$qa = Start-Process $guiHost -ArgumentList '--verify', 'out\qa' -WindowStyle Hidden -Wait -PassThru
$qa.ExitCode
~~~

`--verify <папка> --soak 45 --record` запускает дополнительный 45-секундный прогон и сохраняет последовательность фактических кадров. `-DNFS_GUI_ANALYZE=ON` включает статический анализ MSVC для собственных исходников.

[Первая итерация Stage 01](docs/Stage01.md) · [Сторонние компоненты](THIRD_PARTY_NOTICES.md)
