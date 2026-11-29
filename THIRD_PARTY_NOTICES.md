# Сторонние компоненты

| Компонент | Зафиксированная версия | Лицензия и копия в проекте |
| --- | --- | --- |
| Dear ImGui и официальные Win32/D3D11 backends | `v1.92.9b`, `f1cc2ae15e53a861a874c3034aae6798fde194ab` | MIT, [LICENSE.txt](external/imgui/LICENSE.txt) |
| Barlow Medium и Barlow SemiBold | `1.422`, `697600fcece1685b0ba409eb82868546def9a84e` | SIL Open Font License 1.1, [Barlow-OFL.txt](assets/licenses/Barlow-OFL.txt) |
| MinHook x64 | `v1.3.4` | BSD 2-Clause, [LICENSE.txt](external/minhook/LICENSE.txt) |

Dear ImGui добавлен в виде минимального набора оригинальных файлов исходного кода. Уведомления о поставляемых вместе с ним компонентах `imstb_*` сохранены в соответствующих заголовках. [Тег Dear ImGui](https://github.com/ocornut/imgui/tree/f1cc2ae15e53a861a874c3034aae6798fde194ab)

В поставку включены два немодифицированных TTF. [Репозиторий Barlow](https://github.com/jpt/barlow/tree/697600fcece1685b0ba409eb82868546def9a84e)

В ASI статически включены оригинальные исходники MinHook и его декодера HDE64. [Релиз MinHook](https://github.com/TsudaKageyu/minhook/releases/tag/v1.3.4)

Microsoft Win32, DXGI, Direct3D, D3DCompiler и WIC используются из ОС и Windows SDK. Лицензию собственных компонентов проекта выбирает владелец.

Тексты лицензий находятся в каталоге `licenses` соответствующего комплекта установки.
