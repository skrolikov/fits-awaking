param()

$ErrorActionPreference = 'Stop'
$gameRoot = Split-Path $PSScriptRoot -Parent
$output = Join-Path $gameRoot 'out'
$sites = @(
    @{id='highlands';name='Нагорье';note='Контроль регулярных уступов на открытом склоне.'},
    @{id='massif';name='Массив долины';note='Ближняя долина и склоны вокруг неё; изменена острота гребней.'},
    @{id='talus';name='Осыпной склон';note='Принимающая часть склона; проверка плавного перехода к рыхлому грунту.'},
    @{id='outcrop';name='Пологий контроль';note='Контрольный участок с менее выраженным склоном.'}
)
$stages = @(
    @{id='geo';name='Форма без материалов'}, @{id='grazing-geo';name='Форма / боковой свет'},
    @{id='lit';name='Материалы и свет'}, @{id='grazing-lit';name='Материалы / боковой свет'},
    @{id='normals';name='Нормали вершин'}, @{id='facets';name='Нормали треугольников'},
    @{id='wire';name='Сетка'}, @{id='coverage';name='Покров'},
    @{id='pbr-normals';name='Нормали PBR'}, @{id='material';name='Материалы без освещения'},
    @{id='taa';name='Контроль TAA'}
)
function Read-Metadata([string]$path) {
    $rows = @{}
    foreach ($line in Get-Content -LiteralPath $path -Encoding UTF8) {
        if ($line -match 'Relief (\w+) at (\d+) m: target height ([-\d.]+), LOD (-?\d+), vertex spacing ([\d.]+) m') {
            $rows[($Matches[1] + '-' + $Matches[2])] = @{height=$Matches[3];lod=$Matches[4];spacing=$Matches[5]}
        }
    }
    return $rows
}
$before = Read-Metadata (Join-Path $output 'terrain-shape-baseline.log')
$after = Read-Metadata (Join-Path $output 'terrain-shape-verified-preview.log')
$metadata = @{}
foreach ($site in $sites) {
    foreach ($distance in 80,800,2400) {
        $key = $site.id + '-' + $distance
        $metadata[$key] = @{before=$before[$key];after=$after[$key]}
        foreach ($stage in $stages) {
            $file = 'relief-' + $key + '-' + $stage.id + '.bmp'
            foreach ($folder in 'terrain-shape-before','terrain-shape/bin') {
                if (!(Test-Path -LiteralPath (Join-Path $output ($folder + '/' + $file)))) { throw "Missing native capture: $folder/$file" }
            }
        }
    }
}
$data = ConvertTo-Json -InputObject @{sites=$sites;stages=$stages;metadata=$metadata} -Depth 6 -Compress
$html = @'
<!doctype html><html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>FITS — форма склонов</title><style>
:root{color-scheme:dark;--bg:#151919;--panel:#202626;--line:#3c4947;--muted:#a5b4b0;--accent:#dec996}*{box-sizing:border-box}body{margin:0;background:var(--bg);color:#edf0e8;font:15px/1.55 system-ui,sans-serif}main{max-width:1440px;margin:auto;padding:36px 28px}header{max-width:1000px}small,.muted{color:var(--muted)}.eyebrow{color:var(--accent);font-size:12px;letter-spacing:.15em;text-transform:uppercase}h1{font-size:clamp(29px,4vw,46px);margin:8px 0 14px;line-height:1.15}h2{font-size:20px;margin:24px 0 10px}p{margin:10px 0 18px}a{color:var(--accent)}button,select,input{font:inherit}button,select{background:var(--panel);color:inherit;border:1px solid var(--line);border-radius:6px;padding:8px 13px}button{cursor:pointer}button[aria-pressed=true]{border-color:var(--accent);background:#494334}.controls,.distances{display:flex;gap:10px;align-items:center;flex-wrap:wrap}.controls{padding:16px;background:var(--panel);border:1px solid var(--line);border-radius:9px;margin:24px 0 12px}.controls label{font-size:12px;color:var(--muted);display:grid;gap:5px}.controls select{font-size:14px}.split-control{display:flex;align-items:center;gap:15px;margin:14px 0;color:var(--muted);font-size:13px}.split-control input[type=range]{flex:1;accent-color:var(--accent)}.frame{position:relative;aspect-ratio:1.6;background:#080b0b;border:1px solid var(--line);border-radius:8px;overflow:hidden}.frame img{width:100%;height:100%;object-fit:contain;display:block}.frame #before{position:absolute;inset:0}.seam{position:absolute;top:0;bottom:0;width:1px;background:#f3e2b6;pointer-events:none}.tag{position:absolute;top:12px;padding:4px 9px;background:#101817b8;font-size:12px;border-radius:4px;pointer-events:none}.tag.left{left:12px}.tag.right{right:12px}.caption{display:flex;justify-content:space-between;gap:12px;flex-wrap:wrap;color:var(--muted);font-size:12px;margin:9px 0}.stats{display:grid;grid-template-columns:repeat(4,1fr);gap:10px;margin:20px 0}.stat{padding:13px;border:1px solid var(--line);border-radius:6px;background:var(--panel)}.stat strong{font-size:22px;display:block}.stat span{font-size:11px;color:var(--muted)}.note{padding:15px 18px;border-left:3px solid var(--accent);background:#2a2c24}.columns{display:grid;grid-template-columns:1fr 1fr;gap:28px;border-top:1px solid var(--line);margin-top:28px}.columns p{color:var(--muted)}ul{padding-left:20px}.reference{display:grid;grid-template-columns:1fr 1fr;gap:18px}.reference img{width:100%;aspect-ratio:1.6;object-fit:cover;border-radius:7px}.reference figure{margin:0}.reference figcaption{font-size:12px;color:var(--muted)}footer{border-top:1px solid var(--line);padding-top:18px;margin-top:28px;font-size:13px;color:var(--muted)}[hidden]{display:none!important}@media(max-width:760px){main{padding:24px 14px}.stats{grid-template-columns:1fr 1fr}.columns,.reference{grid-template-columns:1fr}.frame{border-radius:4px}.tag{top:5px;font-size:10px}.controls{padding:10px}}
</style></head><body><main><header><div class="eyebrow">Fire In The Sky / native Vulkan / seed 4550</div><h1>Форма склонов: сравнение</h1><p class="muted">Четыре участка, сохранённые камеры и три исходные дистанции. Кадры позволяют отдельно проверить геометрию, освещение и материалы. Слева показан рельеф до этого этапа, справа — текущий.</p></header>
<section class="controls"><label>Участок<select id="site"></select></label><label>Режим<select id="stage"></select></label><div class="distances" id="distances"><button data-distance="80">80 м</button><button data-distance="800">800 м</button><button data-distance="2400">2,4 км</button></div></section>
<div class="split-control"><label><input type="checkbox" id="compare" checked> Сравнивать</label><input id="split" type="range" min="0" max="100" value="50" aria-label="Граница сравнения"></div>
<section class="frame"><img id="after" alt="Текущий рельеф"><img id="before" alt="Рельеф до изменения"><div class="seam" id="seam"></div><span class="tag left" id="beforeTag">До</span><span class="tag right">Текущий</span></section><div class="caption"><span id="caption"></span><span><a id="beforeLink" target="_blank">Исходный BMP до</a> · <a id="afterLink" target="_blank">Текущий BMP</a></span></div>
<div class="stats"><div class="stat"><strong id="oldHeight"></strong><span>Высота контрольной точки до</span></div><div class="stat"><strong id="newHeight"></strong><span>Высота точки после</span></div><div class="stat"><strong id="spacing"></strong><span>Шаг вершин до → после</span></div><div class="stat"><strong id="lod"></strong><span>LOD до → после</span></div></div><p class="note" id="note"></p>
<div class="columns"><section><h2>Что изменено</h2><ul><li>Регулярные геометрические террасы и две повторяющиеся семьи канавок удалены из высотного поля.</li><li>Ложбины вытягиваются вдоль крупного уклона; глубина зависит от твёрдости породы.</li><li>Нерегулярные трещины локализованы и ослаблены, чтобы не превращать всю поверхность в плитку.</li><li>В демонстрационном массиве сужены округлые вершины гребней.</li><li>Сильные расхождения нормали освещения с плоскостью треугольника ограничиваются; обычное плавное освещение сохранено.</li></ul></section><section><h2>Что ещё ограничивает картинку</h2><p>В сетке остаются крупные треугольники. Детали уже шага вершин могут сглаживаться или искажаться. Адаптивной сетки по линиям разломов и сохранения каждой скальной кромки пока нет.</p><p>Направленные ложбины — статическая процедурная модель. Они не доказывают связность рек и не моделируют перенос осадка. Отдельные скалы, растительность и водные меши в этих кадрах скрыты, чтобы их силуэты не маскировали состояние основного рельефа.</p></section></div>
<h2>Как читать сравнение</h2><p class="muted">Нормали вершин и нормали треугольников показывают разные масштабы описания поверхности. Цвета кодируют направление, а не качество. «Покров» показывает назначение материалов. Контроль TAA использует тот же ракурс с включённым временным сглаживанием. При боковом свете меняется только сохранённое солнечное время.</p><p class="muted">Камеры, объектив 32 мм и экспозиция 0,8 сохранены. Названия 80/800/2400 м относятся к исходной установке камеры: после деформации расстояние до поверхности меняется. Шаг сетки и LOD взяты из журналов фактической выборки. Это представительные контрольные участки; точное положение присланного пользователем кадра неизвестно.</p>
<h2>Визуальные ориентиры из Arts</h2><div class="reference"><figure><a href="../../Concept%20-%20Arts/Arts/Город%20на%20скале%20в%20лучах%20заката.png"><img loading="lazy" src="../../Concept%20-%20Arts/Arts/Город%20на%20скале%20в%20лучах%20заката.png" alt="Скальный массив в концепте"></a><figcaption>Читаемые скальные массы и силуэты — ориентир, а не текущая реализация.</figcaption></figure><figure><a href="../../Concept%20-%20Arts/Arts/Пейзаж%20с%20пустыней%20и%20лесом.png"><img loading="lazy" src="../../Concept%20-%20Arts/Arts/Пейзаж%20с%20пустыней%20и%20лесом.png" alt="Открытый ландшафт в концепте"></a><figcaption>Различие крупных форм, открытого грунта и растительности.</figcaption></figure></div>
<footer><a href="../WORLD_GENERATION.md">Устройство генерации и ограничения</a> · <a href="terrain-shape-release-verification.log">Release: тесты</a> · <a href="terrain-shape-debug-verification.log">Debug: тесты и первый запуск</a> · <a href="terrain-shape-final-release-smoke.log">Release: Vulkan</a> · <a href="terrain-shape-final-debug-smoke.log">Debug: повторный Vulkan</a> · <a href="terrain-shape-verification.txt">Проверки сборки</a> · <a href="terrain-shape-verified-preview.log">Журнал съёмки</a> · <a href="terrain-shape/bin/relief-cameras.txt">Камеры</a></footer>
<script>
const data=@@DATA@@,$=id=>document.getElementById(id);let distance=800;
data.sites.forEach(s=>{const o=new Option(s.name,s.id);$('site').add(o)});data.stages.forEach(s=>$('stage').add(new Option(s.name,s.id)));$('site').value='highlands';$('stage').value='geo';
function split(){const show=$('compare').checked,cut=$('split').value;$('before').hidden=!show;$('seam').hidden=!show;$('beforeTag').hidden=!show;$('before').style.clipPath='inset(0 '+(100-cut)+'% 0 0)';$('seam').style.left=cut+'%'}
function update(){const site=$('site').value,stage=$('stage').value,key=site+'-'+distance,file='relief-'+key+'-'+stage+'.bmp';$('after').src='terrain-shape/bin/'+file;$('before').src='terrain-shape-before/'+file;$('afterLink').href=$('after').src;$('beforeLink').href=$('before').src;const m=data.metadata[key],fmt=n=>Number(n).toLocaleString('ru-RU',{maximumFractionDigits:2});$('oldHeight').textContent=m.before?fmt(m.before.height)+' м':'—';$('newHeight').textContent=m.after?fmt(m.after.height)+' м':'—';$('spacing').textContent=m.before&&m.after?fmt(m.before.spacing)+' → '+fmt(m.after.spacing)+' м':'—';$('lod').textContent=m.before&&m.after?m.before.lod+' → '+m.after.lod:'—';$('note').textContent=data.sites.find(s=>s.id===site).note;$('caption').textContent=data.stages.find(s=>s.id===stage).name+' / '+distance+' м — исходный ракурс';document.querySelectorAll('[data-distance]').forEach(b=>b.setAttribute('aria-pressed',Number(b.dataset.distance)===distance));history.replaceState(null,'','#'+site+'-'+distance+'-'+stage);split()}
$('site').onchange=update;$('stage').onchange=update;$('compare').onchange=split;$('split').oninput=split;$('distances').onclick=e=>{if(e.target.dataset.distance){distance=Number(e.target.dataset.distance);update()}};const match=location.hash.match(/^#(talus|outcrop|highlands|massif)-(80|800|2400)-(.+)$/);if(match){$('site').value=match[1];distance=Number(match[2]);if(data.stages.some(s=>s.id===match[3]))$('stage').value=match[3]}update();
</script></main></body></html>
'@
[IO.File]::WriteAllText((Join-Path $output 'terrain-shape-review.html'), $html.Replace('@@DATA@@', $data), [Text.UTF8Encoding]::new($false))
Write-Output (Join-Path $output 'terrain-shape-review.html')
