# Границы CMake-целей

Internal ASI — целевая реализация. Test Host использует общий проход FrameGui для разработки и автоматизированных проверок. Требования этих двух режимов определяют архитектуру, оптимизацию и критерии приёмки.

Таблица показывает прямые зависимости между целями проекта. `PUBLIC` передаёт include-каталоги и требования компиляции потребителям. Для статических и объектных библиотек `PRIVATE` может передать библиотеку конечному линкеру через `LINK_ONLY`. Системные библиотеки указаны у их прямых потребителей в [CMakeLists.txt](../CMakeLists.txt).

| Цель | Назначение | PUBLIC | PRIVATE |
| --- | --- | --- | --- |
| `nfs_core` | Цвет, геометрия, анимационная математика | — | — |
| `nfs_settings` | Модель, валидация и кодек INI | `nfs_core` | — |
| `nfs_settings_win32` | Local AppData, чтение и атомарная замена INI | `nfs_settings` | — |
| `nfs_log_win32` | Файловый журнал, вывод Win32 и ошибки HRESULT | — | — |
| `nfs_imgui` | Ядро Dear ImGui | — | — |
| `nfs_imgui_win32`, `nfs_imgui_dx11` | Платформенный и графический бэкенды | `nfs_imgui` | — |
| `nfs_ui` | Тема, компоновка и виджеты | `nfs_core`, `nfs_settings`, `nfs_imgui` | `nfs_log_win32` |
| `nfs_platform_win32` | Оконный ввод Test Host | — | `nfs_ui`, `nfs_imgui_win32` |
| `nfs_renderer_dx11` | Полноэкранные проходы, поверхности и GPU blur | — | `nfs_log_win32` |
| `nfs_frame_gui_dx11` | Внутрикадровая отрисовка FrameGui | `nfs_renderer_dx11` | `nfs_ui`, `nfs_imgui_dx11`, `nfs_log_win32` |
| `nfs_min_hook` | MinHook для игровой интеграции | — | — |
| `nfs_gui_host_code` | Окно, синтетическая сцена и проверки стенда | — | `nfs_ui`, `nfs_settings_win32`, `nfs_log_win32`, `nfs_platform_win32`, `nfs_frame_gui_dx11`, оба бэкенда ImGui |
| `nfs_gui_host`, `gui_asi_module` | Test Host и его отдельная версия для стенда ASI Loader | — | `nfs_gui_host_code` |
| `nfs_game_asi` | Запуск ASI, FrameSession, игровой ввод и жизненный цикл swap chain | — | `nfs_ui`, `nfs_settings_win32`, `nfs_log_win32`, `nfs_frame_gui_dx11`, оба бэкенда ImGui, `nfs_min_hook` |

FrameGui работает с D3D11.1. FrameSession принадлежит игровой интеграции. Заголовки проекта доступны через каталог соответствующей цели. Ядро и каждый бэкенд ImGui экспортируют свой набор заголовков.

Архивная цель `nfs_game_overlay` подключается только при `NFS_GUI_BUILD_EXTERNAL_OVERLAY=ON`. Её зависимости и правило установки заданы в собственном CMake-каталоге. Разработка оверлея заморожена. [CMake-цель External Overlay](../tools/game_overlay/CMakeLists.txt)

## Проверки

- `gui.core` тестирует вычисления и INI-кодек в памяти с `nfs_core` и `nfs_settings`.
- `settings.storage` проверяет Win32-хранилище, CRLF и сохранность старого файла при отказе атомарной замены.
- `game.keyboard` проверяет игровой ввод с Win32-бэкендом. DX11-бэкенда и рендерера в его линковке нет.
- `gui.dx11` и `gui.dx11-fallback` проверяют общий проход и интерфейс в Test Host. Запуск ASI в `NFS16.exe` проверяет игровую интеграцию.
- [Architecture.cmake](../cmake/Architecture.cmake) проверяет прямые связи, link interface и отсутствие общего include-каталога `src` при конфигурации.
- Windows CI собирает Internal ASI и Test Host в Release и запускает три теста без графического устройства. Скрипт проверки сверяет итоговые библиотеки тестов через CMake File API, включая транзитивную линковку. [Windows CI](../.github/workflows/windows.yml) · [VerifyTestLinks.ps1](../cmake/VerifyTestLinks.ps1)

Полный граф текущей конфигурации можно получить с системными библиотеками и тестовыми целями.

~~~powershell
cmake --preset vs2026 --graphviz=out/dependencies.dot
~~~

Корневая сборка рассчитана на Windows x64 и MSVC. Для графических проверок Test Host и запуска Internal ASI нужен интерактивный Windows-сеанс. [Сборка и запуск](../README.md#сборка-и-запуск)
