# YouTube Music Player Plugin for Overgrid

Отдельный нативный C++20 плагин YouTube Music (`ytmusic.player`) для **Overgrid**.

## Структура проекта

- `CMakeLists.txt` — конфигурация сборки (`ytmusic_plugin.dll`, статический CRT `/MT`, WebView2).
- `plugin.json` — манифест плагина для Overgrid.
- `sdk/overgrid_plugin_sdk.h` — заголовочный файл Overgrid Plugin SDK.
- `src/` — исходный код плагина (движок WebView2, JS-мост, UI виджетов, кэш обложек, настройки, сканер расширений браузеров).
- `scripts/build-plugin.ps1` — сборка Release и упаковка в `dist/ytmusic-player.goplugin`.
- `dist/` — собранные пакеты плагина (`.goplugin`).

## Сборка и упаковка

```powershell
.\scripts\build-plugin.ps1
```

Готовый архив `dist/ytmusic-player.goplugin` можно установить напрямую через менеджер плагинов Overgrid.
