# Stage 01 — Game Integration

> Архивный отчёт о реализации External Overlay. Разработка и исследование его дефектов приостановлены. Целевая реализация проекта — Internal ASI. [Сборка Internal ASI](InternalIntegration.md) · [Опциональная сборка External Overlay](../README.md#external-overlay)

## Статус

Release-сборка `NFS2015Overlay.exe` показывает существующий **Main / General** поверх окна Need for Speed 2015. Оверлей использует ту же библиотеку `nfs_gui` версии 0.1.1, что и Test Host со второй итерацией GUI из задания. Виджеты, тема, анимации, RGB, масштаб, конфигурация и шейдер размытия общие для обоих приложений.

У установленной Steam-версии подтверждены App ID `1262540`, Build ID `10351394` и формат `NFS16.exe` AMD64 PE32+. В запущенном процессе обнаружены `d3d11.dll` и `dxgi.dll`. EA описывает отрисовку Need for Speed на Frostbite. Точная ревизия Frostbite в этом билде не установлена. [Публикация EA о Frostbite](https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/s2016-pbs-frostbite-sky-clouds-new.pdf) · [Steam](https://store.steampowered.com/app/1262540/Need_for_Speed/)

Поддерживаемый API для сторонней отрисовки внутри установленной сборки подтвердить не удалось. Steamworks описывает управление встроенным Steam Overlay, включая открытие его диалогов и страниц. Документированной точки подключения произвольного GUI к рендереру игры эти API не предоставляют. На этом этапе выбран внешний оверлей. Это решение не устанавливает техническую невозможность внутренней интеграции. [Steamworks Overlay](https://partner.steamgames.com/doc/features/overlay)

## Реализация

- Отдельное окно Win32 совмещено с клиентской областью игры. Прозрачная цепочка обмена DirectComposition и собственное устройство D3D11 изолируют графические ресурсы оверлея. Изменения размера обрабатываются в его собственной цепочке обмена. [DirectComposition swap chain](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/nf-dxgi1_2-idxgifactory2-createswapchainforcomposition)
- Windows Graphics Capture запрашивает кадры только указанного окна. Подходящая клиентская область копируется на GPU в текстуру общего шейдера blur. Размытие пересчитывается при новом подходящем кадре или изменении силы. До первого кадра, при отключённом blur или недоступном захвате используется полупрозрачный фон. Windows управляет видимостью рамки захвата. [Захват окна по HWND](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow) · [Windows Graphics Capture](https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/screen-capture)
- Insert регистрируется через Win32, пока активна игра или панель. Открытое меню использует обычный оконный ввод. Закрытие освобождает захват мыши и фоновые текстуры, возвращает фокус игре и останавливает отрисовку. При переключении на другое окно оверлей скрывается. При завершении процесса игры оверлей записывает свои настройки и выходит. [RegisterHotKey](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerhotkey) · [SetForegroundWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow)

## Ручной запуск

1. Запустите Steam-издание NFS 2015 и дождитесь стартового экрана в **оконном режиме**. Если запуск из Steam не создаёт окно игры, откройте карточку Need for Speed в EA app. В проверенной установке на карточке была указана лицензия **Deluxe на платформе Steam**.
2. Запустите `out/stage01-overlay/NFS2015Overlay.exe`. Рядом должны остаться `assets/fonts/Barlow-Medium.ttf` и `assets/fonts/Barlow-SemiBold.ttf`. В той же папке находится `NFS2015GuiHost.exe`.
3. Верните фокус игре и нажмите **Insert**. Если Windows оставила фокус игре при открытии панели, щёлкните по панели. **Insert** закрывает меню, **Home** возвращает его в центр. Для перетаскивания используйте область с точками справа в заголовке. Колесо прокручивает страницу, **Tab** и стрелки перемещают фокус, **Escape** закрывает раскрытый элемент.
4. Чтобы завершить оверлей, нажмите **Alt+F4** при фокусе на открытой панели или штатно закройте игру.

Проверенная среда — Windows 11 x64 24H2, AMD Radeon RX 9070 XT. Для Release нужен Microsoft Visual C++ Redistributable v14 x64, если он ещё не установлен. Захват окна использует системные D3D11, DirectComposition и Windows Graphics Capture. Microsoft указывает Windows 10 1903 как минимум для API захвата по HWND. Эта сборка проверена на Windows 11. [Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) · [Требования API](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow)

Оверлей записывает `settings.ini`, `overlay.log` и ошибки запуска в `last-error.log` внутри `%LOCALAPPDATA%\NFS2015Gui\Overlay`. Для сброса завершите текущий процесс оверлея и запустите эту команду из корня проекта. Стандартные значения запишутся при штатном выходе.

```powershell
& '.\out\stage01-overlay\NFS2015Overlay.exe' --reset-settings
```

Для запуска с полупрозрачным материалом без захвата передайте `--no-blur`. Если Insert занят другой программой, причина появится в `overlay.log`. После выхода можно задать в `settings.ini` `menu_key=35` для End или `menu_key=120` для F9. При сбросе возвращается Insert.

Если из-за чёрного экрана недоступно меню настроек, закройте игру и сохраните копию файла `Need For Speed\settings\PROFILEOPTIONS_profile` из папки «Документы». В проверочном запуске использовались `GstRender.FullscreenEnabled 0`, `GstRender.ResolutionWidth 1600` и `GstRender.ResolutionHeight 900`. Измените эти три существующие строки, запустите игру заново и после проверки верните исходные значения при закрытой игре.

## Результаты проверки

| Среда | Результат |
| --- | --- |
| NFS 2015 Steam, оконный режим, клиент 1280×720 | Проверены открытие с Insert в установленном Release, реальные кадры игры для blur, совмещение окна, прозрачные поля, нажатие тестовой кнопки и возврат фокуса игре после закрытия оверлея. Сверка пикселей рабочего стола подтвердила композицию. D3D11 debug layer оверлея вернул ноль предупреждений и ошибок. |
| NFS 2015 Steam, обычный запуск оверлея | Проверены повторное открытие после переключения окон и автоматический выход оверлея при штатном закрытии игры. После выхода в конфигурации записаны Insert и стандартные параметры GUI. |
| NFS 2015 Steam, исходный полноэкранный режим | При запуске клиент был 2560×1440, захват возвращал чёрный экран и совместная проверка фокуса и кадра не прошла. Эксклюзивный полноэкранный режим для этого способа запуска не поддерживается. |
| Отдельный процесс с контрольным окном | Проверены удержание и повторное нажатие Insert, шесть циклов открытия и закрытия, возврат фокуса, переключение на другое окно, изменение размера с переходом в безрамочный режим, сворачивание, восстановление и завершение процесса. При закрытом меню не отправлялись новые кадры, захват освобождался. |
| Test Host | В Debug и Release прошли `gui.core`, `gui.dx11` и `gui.dx11-fallback`. Проверки включают курсор и ввод, перетаскивание, слайдеры, Color Picker, Combo Box, Escape и popup, прокрутку, Animated RGB, масштаб, настройки, изменение размеров и пересоздание D3D11. |

Для оконного прогона временно изменил три параметры графического профиля игры — полноэкранный режим, ширину и высоту. Игра фактически создала клиент 1280×720. После завершения проверочного запуска вернул исходные значения 2560×1440 и полноэкранный режим. Перед ручным тестом переключите игру в оконный режим. EA описывает этот параметр в меню настроек и сочетание **Alt+Enter**. В первом полноэкранном запуске сочетание не вывело окно из чёрного экрана. [EA о параметрах окна](https://forums.ea.com/discussions/need-for-speed-franchise-discussion-en/no-technical-support/9390278/replies/9390279)

Безрамочный режим и смена графических параметров во время игры требуют отдельного прогона на NFS. Оверлей настроен на SDR-захват. Сравнение FPS и времени кадров игры по пяти сценариям не проводилось. Проверенный признак нагрузки в простое — отсутствие отрисовки и активной сессии захвата при закрытом меню.

[Кадр Release поверх стартового экрана NFS 2015](../out/game-integration-evidence/game-windowed-final/NFS2015-Windowed-Overlay.png) · [Протокол проверки в NFS](../out/game-integration-evidence/game-windowed-final/verification.txt) · [Журнал обычного запуска](../out/game-integration-evidence/game-windowed-final/production-overlay.log) · [Протокол контрольного окна](../out/game-integration-evidence/fixture-release-installed/verification.txt)

## Сборка

Проверены конфигурации Debug и Release на x64 MSVC 19.51, Windows SDK 10.0.26100.0 и CMake 4.4.4.

```powershell
cmake --preset vs2026 -B out/game-integration-build -DNFS_GUI_BUILD_EXTERNAL_OVERLAY=ON
cmake --build out/game-integration-build --config Release
ctest --test-dir out/game-integration-build -C Release --output-on-failure
cmake --install out/game-integration-build --config Release --prefix out/stage01-overlay
```

Параметр `--verify <папка>` запускает проверку с отдельным контрольным окном. Для `--verify-game <папка>` заранее откройте оконную NFS, верните ей фокус и один раз нажмите Insert. Сценарий сохранит кадры и протокол, а затем проверит возврат фокуса при закрытии панели. Оба режима проверки используют временную конфигурацию GUI.

## Изменённые файлы

- `CMakeLists.txt` — отдельная цель `nfs_game_overlay`, установка обоих приложений и общих ресурсов.
- `src/gui/gui.hpp`, `src/gui/gui.cpp` — мгновенное завершение видимости окна при передаче фокуса.
- `src/platform/win32/input.hpp`, `src/platform/win32/input.cpp` — общий ввод с выбором источника команды открытия.
- `tools/game_overlay/main.cpp`, `overlay.hpp`, `overlay.cpp` — запуск, окно, настройки и жизненный цикл.
- `tools/game_overlay/target.hpp`, `target.cpp`, `capture.hpp`, `capture.cpp`, `renderer.hpp`, `renderer.cpp` — поиск окна и проверка границ, обработка WGC и отдельная DX11-композиция.
- `tools/game_overlay/verification.cpp` — проверки соединения с контролируемым процессом и окном Steam-версии.
- `README.md`, `docs/GameIntegration.md` — инструкция и отчёт.
