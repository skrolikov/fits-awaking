# FITS — контрольные замеры

16.12.2026: Intel Arc Graphics, Vulkan 1.3, Release, High, 1280×800. Из корня: `& .\Game\out\release\bin\fits.exe --profile-terrain --water-preview --watershed-preview --no-validation`. Исходные данные — Game/out/render-audit-1216/before/{profile-fps.csv,fits.log} и перечисленные в журнале BMP. Не использовать старые BMP без записи Screenshot в журнале запуска.

Профиль: 10 кадров прогрева, 24 образца, медианы GPU timestamps и времени цикла CPU с ожиданием fence. Время подготовки ландшафта вне выборки. В водных preview пишется одиночный GPU-замер, не медиана. Время погоды и адаптация экспозиции в исходном запуске не фиксированы.
