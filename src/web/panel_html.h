#pragma once
// Troll Bot — the embedded web panel. One page, Russian UI, dark, mobile-first, vanilla JS,
// no external assets. Served from flash by WebPanel at GET /.
//
// The button lists in the script mirror the enums in core/types.h: the array index IS the
// enum value that /api/cmd receives. Keep them in the same order when an enum changes.
#include <Arduino.h>

namespace troll {

const char PANEL_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="ru"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Troll Bot</title>
<style>
:root{--bg:#121417;--card:#1b1f24;--line:#2a3038;--fg:#e6e8eb;--dim:#8b939d;--acc:#f2b950;--ok:#5fc46b;--bad:#e05a4f;--blue:#5aa9e6}
*{box-sizing:border-box}html{-webkit-text-size-adjust:100%}
body{margin:0;background:var(--bg);color:var(--fg);font:16px/1.4 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
header{padding:14px 16px 8px}h1{margin:0 0 6px;font-size:22px}h2{font-size:18px;margin:18px 0 8px}
h3{font-size:15px;margin:14px 0 6px;color:var(--dim);font-weight:600}
#chips{display:flex;flex-wrap:wrap;gap:6px}
.chip{font-size:13px;padding:3px 9px;border-radius:12px;background:var(--card);border:1px solid var(--line);color:var(--dim)}
.chip.ok{color:var(--ok);border-color:var(--ok)}.chip.bad{color:var(--bad);border-color:var(--bad)}.chip.acc{color:var(--acc);border-color:var(--acc)}
nav{position:sticky;top:0;display:flex;overflow-x:auto;background:var(--bg);border-bottom:1px solid var(--line);z-index:2}
nav button{flex:1 0 auto;background:none;border:0;border-bottom:2px solid transparent;color:var(--dim);padding:10px 12px;font-size:15px}
nav button.on{color:var(--acc);border-bottom-color:var(--acc)}
main{padding:0 16px 40px;max-width:720px;margin:0 auto}section{display:none}section.on{display:block}
.card{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:12px;margin:10px 0}
.row{display:flex;justify-content:space-between;gap:12px;padding:5px 0;border-bottom:1px solid var(--line)}
.row:last-child{border-bottom:0}.row span:first-child{color:var(--dim)}.row span:last-child{text-align:right}
.bar{height:8px;background:#0d0f12;border-radius:4px;overflow:hidden;margin-top:4px}.bar i{display:block;height:100%;background:var(--acc)}
.btns{display:flex;flex-wrap:wrap;gap:8px}
button.b{background:#262c34;color:var(--fg);border:1px solid var(--line);border-radius:8px;padding:9px 12px;font-size:15px;cursor:pointer}
button.b:active{background:#343c46}button.b.acc{background:var(--acc);color:#1a1200;border-color:var(--acc);font-weight:600}
button.b.bad{border-color:var(--bad);color:var(--bad)}button.b:disabled{opacity:.4}
label.f{display:block;margin:10px 0 4px;color:var(--dim);font-size:14px}
input[type=text],input[type=password],input[type=number],select{width:100%;background:#0d0f12;color:var(--fg);border:1px solid var(--line);border-radius:8px;padding:9px 10px;font-size:16px}
input[type=range]{width:100%}.chk{display:flex;align-items:center;gap:10px;padding:8px 0}.chk input{width:22px;height:22px}
.two{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.prank{padding:10px 0;border-bottom:1px solid var(--line)}.prank:last-child{border-bottom:0}.prank.off{opacity:.45}
.prank .t{display:flex;justify-content:space-between;align-items:center;gap:10px}.prank small{color:var(--dim);display:block;margin-top:3px}
.pad{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;max-width:260px}.pad button{font-size:22px;padding:14px 0}
.st{padding:10px 0;border-bottom:1px solid var(--line)}.st:last-child{border-bottom:0}
.st .t{display:flex;justify-content:space-between;align-items:center;gap:10px}.st small{color:var(--dim);display:block;margin-top:4px;word-break:break-word}.st p{margin:6px 0 0}
.prog{height:10px;background:#0d0f12;border-radius:5px;overflow:hidden;margin:8px 0}.prog i{display:block;height:100%;background:var(--blue);width:0}
#toast{position:fixed;left:50%;bottom:24px;transform:translateX(-50%);background:#2b3139;padding:10px 16px;border-radius:10px;opacity:0;transition:opacity .2s;pointer-events:none;max-width:90vw}
#toast.on{opacity:1}.dim{color:var(--dim)}p{margin:6px 0}
h1 .chip{vertical-align:middle;margin-left:8px;font-weight:400}body.lite .wheels{display:none}
</style></head><body>
<header><h1>Troll Bot <span class="chip" id="variant"></span></h1><div id="chips"></div></header>
<nav id="tabs"><button data-t="state" class="on">Состояние</button><button data-t="pranks">Проказы</button><button data-t="film">Съёмка</button><button data-t="sensors">Датчики</button><button data-t="settings">Настройки</button><button data-t="update">Обновление</button></nav>
<main>

<section id="t-state" class="on">
<h2>Состояние</h2>
<div class="card" id="stateRows"></div>
<div class="card"><h3>Настроение</h3>
<div>Скука <span class="dim" id="m0v"></span><div class="bar"><i id="m0"></i></div></div>
<div style="margin-top:8px">Обида <span class="dim" id="m1v"></span><div class="bar"><i id="m1"></i></div></div>
<div style="margin-top:8px">Наглость <span class="dim" id="m2v"></span><div class="bar"><i id="m2"></i></div></div>
<div style="margin-top:8px">Усталость <span class="dim" id="m3v"></span><div class="bar"><i id="m3"></i></div></div>
</div>
<div class="btns"><button class="b" onclick="cmd('sleep')">Уложить спать</button><button class="b" onclick="cmd('wake')">Разбудить</button><button class="b" onclick="cmd('reset_mood')">Сбросить настроение</button></div>
</section>

<section id="t-pranks">
<h2>Проказы</h2>
<p class="dim">Полоска показывает, насколько проказа тебя задевает по опыту робота. Запуск отсюда идёт мимо расписания.</p>
<div class="btns"><button class="b bad" onclick="api('/api/prank/stop',{})">Остановить текущую</button></div>
<div class="card" id="prankList"></div>
</section>

<section id="t-film">
<h2>Режим съёмки</h2>
<div class="card"><label class="chk"><input type="checkbox" id="film" onchange="cmd('film',this.checked?1:0)">Режим съёмки: без пауз, без тихих часов, без ожидания</label></div>
<h3>Выражения</h3><div class="btns" id="bExpr"></div>
<h3>Жесты</h3><div class="btns" id="bGest"></div>
<h3>Звуки</h3><div class="btns" id="bSnd"></div>
<div class="wheels">
<h3>Манёвры</h3>
<label class="f">Параметр (см, градусы или секунды)</label><input type="number" id="mparam" value="10">
<div class="btns" id="bMan" style="margin-top:8px"></div>
<h3>Колёса</h3>
<div class="two"><div><label class="f">Скорость</label><input type="range" id="dspd" min="30" max="100" value="60"></div>
<div><label class="f">Длительность</label><select id="dms"><option>200</option><option selected>300</option><option>500</option><option>1000</option></select></div></div>
<div class="pad" style="margin-top:8px" id="pad"></div>
</div>
<h3>Подбросить событие</h3>
<p class="dim">Робот отреагирует так, будто датчик это увидел.</p>
<div class="two"><select id="evsel"></select><button class="b" onclick="cmd('provoke',+$('#evsel').value)">Отправить</button></div>
</section>

<section id="t-sensors">
<h2>Датчики</h2>
<div class="card" id="sensRows"></div>
<div class="btns"><button class="b wheels" onclick="api('/api/calibrate/cliff',{})">Откалибровать край</button><button class="b" onclick="api('/api/calibrate/touch',{})">Откалибровать касание</button><button class="b" onclick="api('/api/heading/reset',{})">Хозяин прямо передо мной</button></div>
<p class="dim"><span class="wheels">Калибровка края: робот стоит на столе всеми тремя датчиками. </span>Калибровка касания: ничего не трогать.</p>
<h2>Самопроверка</h2>
<p class="dim">Робот по очереди проверяет свои модули. На это время проказы и реакции выключены. Часть пунктов оцениваешь ты: смотришь на экран, слушаешь звук, касаешься площадок, хлопаешь в ладоши.</p>
<div class="btns"><button class="b acc" onclick="stRun('all')">Проверить всё</button><button class="b wheels" onclick="if(confirm('Подними робота. Колёса должны быть в воздухе.'))stRun('motors')">Проверить моторы</button></div>
<div class="two" style="margin-top:8px"><select id="stMod"></select><button class="b" onclick="stRun($('#stMod').value)">Проверить модуль</button></div>
<p id="stNow"></p>
<div class="card" id="stRows"><p class="dim">Проверка ещё не запускалась.</p></div>
</section>

<section id="t-settings">
<h2>Настройки</h2>
<div class="card">
<label class="f">Уровень вредности</label>
<select id="toxicity"><option value="0">0: спокойный, без проказ</option><option value="1">1: изредка</option><option value="2">2: обычный</option><option value="3">3: настоящий тролль</option></select>
<label class="chk"><input type="checkbox" id="quietEnabled">Тихие часы (без шумных проказ)</label>
<div class="two"><div><label class="f">С часа</label><input type="number" id="quietFrom" min="0" max="23"></div><div><label class="f">До часа</label><input type="number" id="quietTo" min="0" max="23"></div></div>
<label class="f">Часовой пояс, часов от UTC</label><input type="number" id="tzOffsetHours" min="-12" max="14">
<label class="chk"><input type="checkbox" id="soundEnabled">Звук</label>
<label class="f">Громкость динамика <span class="dim" id="volv"></span></label><input type="range" id="volume" min="0" max="100" oninput="$('#volv').textContent=this.value+'%'">
<label class="chk wheels"><input type="checkbox" id="wheelsEnabled">Колёса (выключи, если робот без шасси)</label>
<label class="chk"><input type="checkbox" id="packNewYear">Новогодний набор: колпак над глазами, бубенцы, проказа «Подарков не будет»</label>
<div class="two"><div><label class="f">Добрый после включения, мин</label><input type="number" id="honeymoonMin" min="0" max="600"></div><div><label class="f">Спать без хозяина через, мин</label><input type="number" id="sleepAfterMin" min="1" max="1440"></div></div>
<label class="f">Глубокий сон без хозяина через, мин (0 = никогда)</label><input type="number" id="deepSleepAfterMin" min="0" max="10080">
</div>
<div class="card"><h3>Wi-Fi</h3>
<label class="f">Сеть</label><input type="text" id="wifiSsid" autocomplete="off">
<label class="f">Пароль</label><input type="password" id="wifiPass" autocomplete="off">
<label class="f">Имя в сети (troll → http://troll.local)</label><input type="text" id="hostname" maxlength="31">
<p class="dim" id="wifiNote"></p>
<p class="dim">Пустые поля ничего не стирают. Пароль можно не вводить заново, если меняешь только другие настройки.</p>
<div class="btns"><button class="b bad" onclick="forget('wifiForget','Забыть сеть Wi-Fi? Робот останется только со своей точкой доступа.')">Забыть сеть</button></div>
</div>
<div class="card"><h3>Пороги датчиков</h3>
<div class="wheels">
<div class="two"><div><label class="f">Край слева, 0 = авто</label><input type="number" id="cliff0" min="0" max="4095"></div><div><label class="f">Край справа, 0 = авто</label><input type="number" id="cliff1" min="0" max="4095"></div></div>
<label class="f">Край сзади, 0 = авто</label><input type="number" id="cliff2" min="0" max="4095">
<p class="dim">0 у края = подобрать автоматически при включении.</p>
</div>
<label class="f">Касание, % от покоя</label><input type="number" id="touchThresholdPct" min="101" max="300">
</div>
<div class="btns"><button class="b acc" id="saveBtn" onclick="saveSettings()" disabled>Сохранить</button><button class="b" onclick="loadSettings()">Отменить</button></div>
<h3>Опасная зона</h3>
<div class="btns"><button class="b bad" onclick="if(confirm('Стереть всё, чему робот научился?'))cmd('reset_learning')">Сбросить обучение</button><button class="b bad" onclick="if(confirm('Перезагрузить робота?'))api('/api/reboot',{})">Перезагрузить</button></div>
</section>

<section id="t-update">
<h2>Обновление</h2>
<div class="card"><h3>Прошивка</h3><p class="dim">Файл firmware.bin из .pio/build/esp32s3_full или .pio/build/esp32s3_lite, по версии робота.</p>
<input type="file" id="fwFile" accept=".bin"><div class="btns" style="margin-top:8px"><button class="b acc" onclick="upload('/update','fwFile')">Загрузить прошивку</button></div></div>
<div class="card"><h3>Файловая система</h3><p class="dim">Файл littlefs.bin со звуками. Робот замолчит на время записи.</p>
<input type="file" id="fsFile" accept=".bin"><div class="btns" style="margin-top:8px"><button class="b" onclick="upload('/updatefs','fsFile')">Загрузить файлы</button></div></div>
<div class="prog"><i id="upBar"></i></div><p id="upMsg" class="dim"></p>
<p class="dim">Версия прошивки: <span id="fw"></span></p>
</section>

</main>
<div id="toast"></div>
<script>
const $=s=>document.querySelector(s);
const EXPR=['Нейтральный','Сонный','Спит','Скучает','Самодовольный','Замышляет','Злодейский','Злой','Обиженный','Невинный','Удивлённый','Испуганный','Кружится голова','Мёртвый','Грустный','Подозрительный','Дразнит','Довольный'];
const GEST=['Ничего','Смотреть на хозяина','Отвернуться','Мотать головой','Кивнуть','Ёрзать','Замах лапой','Удар лапой','Постучать лапой','Убрать лапу','Укусить','Тявкать','Уши назад','Уши вверх','Насторожить уши','Вилять хвостом','Хвост вниз','Дёрнуть хвостом','Барахтаться','Дрожать','Дремать','Потянуться','Поклон','Расслабиться'];
const SND=['Тишина','Бип','Чирп вверх','Чирп вниз','Датчик дыма','Тревога','Тик','Мурлыканье','Пффф','Крик','Хе-хе','Злодейский смех','Фырк','Вздох','Зевок','Рык','Уведомление','Грустный тромбон','Пук','Помехи','Бла-бла','Мяу','Бубенцы'];
const MAN=['Ничего','Стоп','Вперёд, см','Назад, см','Поворот, °','К направлению, °','К краю','Край справа','Вдоль края','Нос над краем','Увернуться','Дрожать','Бродить, с'];
const MANP=[2,3,4,5,12];
const EVS=['Нет','Касание головы','Отпустили голову','Касание спины','Отпустили спину','Касание носа','Отпустили нос','Долго гладят голову','Тряска','Свободное падение','Приземлился','Перевернули','Поставили ровно','Подняли','Опустили','Толкнули','Край спереди','Край сзади','Край чист','Хлопок','Крик','Разговор','Тишина','Хозяин пришёл','Хозяин ушёл','Хозяин близко','Хозяин далеко','Хозяин наклонился','Хозяин отклонился','Предмет впереди','Предмет исчез','Кнопка выключения','Долгая кнопка','Батарея низкая','Батарея критическая','Зарядка подключена','Зарядка отключена','Wi-Fi есть','Wi-Fi пропал','Время получено','Тик'];
const STATES={boot:'Загружается',sleep:'Спит',idle:'Ничего не делает',scheming:'Что-то замышляет',prank:'Проказничает',reflex:'Реагирует',held:'В руках',falling:'Падает',dead:'Лежит без чувств',offended:'Обиделся',lowbattery:'Садится батарея'};
const STM={board:'Плата',fs:'Память и звуки',power:'Питание',i2c:'Шина I2C',imu:'Гироскоп',tof:'Дальномер',cliff:'Датчики края',touch:'Касание',mic:'Микрофон',radar:'Радар',display:'Экран',buzzer:'Пищалка',speaker:'Динамик',servos:'Сервоприводы',motors:'Моторы',wifi:'Wi-Fi'};
const STV={PASS:['исправно','ok'],FAIL:['неисправно','bad'],SKIP:['пропущено',''],CHECK:['оцени сам','acc']};
let tab='state',pranksBuilt='',toastT=0,sounds=null,settingsOk=false,stT=0;

function toast(m){const t=$('#toast');t.textContent=m;t.classList.add('on');clearTimeout(toastT);toastT=setTimeout(()=>t.classList.remove('on'),2200)}
async function api(u,b){const c=new AbortController(),tm=setTimeout(()=>c.abort(),b?8000:3000);try{const r=await fetch(u,b?{method:'POST',headers:{'Content-Type':'application/json','X-Troll':'1'},body:JSON.stringify(b),signal:c.signal}:{signal:c.signal});const j=await r.json();if(b)toast(j.msg||(j.ok?'Готово':'Ошибка'));return j}catch(e){if(b)toast('Нет связи с роботом');return null}finally{clearTimeout(tm)}}
async function forget(k,q){if(!confirm(q))return;const b={};b[k]=true;const r=await api('/api/settings',b);if(r&&r.ok!==false)loadSettings()}
function cmd(id,arg,text){const b={id:id};if(arg!==undefined)b.arg=arg;if(text!==undefined)b.text=text;return api('/api/cmd',b)}
function yn(v){return v?'да':'нет'}
function mmss(ms){ms=Math.max(0,ms|0);const s=Math.floor(ms/1000);const h=Math.floor(s/3600),m=Math.floor(s%3600/60),c=s%60;return (h?h+':':'')+(h?String(m).padStart(2,'0'):m)+':'+String(c).padStart(2,'0')}
function ago(ms){if(ms<60000)return'только что';const m=Math.floor(ms/60000);if(m<60)return m+' мин назад';return Math.floor(m/60)+' ч '+(m%60)+' мин назад'}
function rows(el,list){el.innerHTML=list.map(r=>'<div class="row"><span>'+r[0]+'</span><span>'+r[1]+'</span></div>').join('')}
function chip(t,c){return'<span class="chip '+(c||'')+'">'+t+'</span>'}

document.querySelectorAll('#tabs button').forEach(b=>b.onclick=()=>{tab=b.dataset.t;document.querySelectorAll('#tabs button').forEach(x=>x.classList.toggle('on',x===b));document.querySelectorAll('main section').forEach(s=>s.classList.toggle('on',s.id==='t-'+tab));if(tab==='sensors'){pollSensors();stPoll()}if(tab==='settings')loadSettings()});

function esc(t){return String(t).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}
function stRender(r){
$('#stNow').textContent=r.running?'Идёт проверка'+(r.current?': '+(STM[r.current]||r.current):'')+'. '+(r.promptRu||''):(r.aborted?'Проверка не состоялась: мозг робота не встал на паузу или идёт обновление.':'');
if(!r.runId)return;
const s=r.summary,head=r.running?'':'<div class="st"><b>Итог</b><small>исправно '+s.pass+', неисправно '+s.fail+', пропущено '+s.skip+', оцени сам '+s.check+'</small></div>';
$('#stRows').innerHTML=head+r.results.map(x=>{const v=STV[x.verdict]||[x.verdict,''];return'<div class="st"><div class="t"><b>'+(STM[x.module]||x.module)+'</b>'+chip(v[0],v[1])+'</div><small>'+esc(x.detail)+'</small>'+(x.hintRu?'<p>'+esc(x.hintRu)+'</p>':'')+'</div>'}).join('')||'<p class="dim">Жду первый результат.</p>';
}
async function stPoll(){clearTimeout(stT);const r=await api('/api/selftest/result');if(!r||r.ok===false)return;stRender(r);if(r.running)stT=setTimeout(stPoll,500)}
async function stRun(m){try{const r=await fetch('/api/selftest?module='+encodeURIComponent(m),{headers:{'X-Troll':'1'}});const j=await r.json();toast(j.msg||(j.ok?'Готово':'Ошибка'))}catch(e){toast('Нет связи с роботом')}stPoll()}

function buildButtons(){
$('#bExpr').innerHTML=EXPR.map((n,i)=>'<button class="b" onclick="cmd(\'express\','+i+')">'+n+'</button>').join('');
$('#bGest').innerHTML=GEST.map((n,i)=>i?'<button class="b" onclick="cmd(\'gesture\','+i+')">'+n+'</button>':'').join('');
$('#bSnd').innerHTML=SND.map((n,i)=>i?'<button class="b" id="snd'+i+'" onclick="cmd(\'say\','+i+')">'+n+'</button>':'').join('');
$('#bMan').innerHTML=MAN.map((n,i)=>i?'<button class="b" onclick="man('+i+')">'+n+'</button>':'').join('');
const P=[['↖',.4,1],['↑',1,1],['↗',1,.4],['←',-1,1],['■',0,0],['→',1,-1],['↙',-.4,-1],['↓',-1,-1],['↘',-1,-.4]];
$('#pad').innerHTML=P.map(p=>'<button class="b" onclick="drive('+p[1]+','+p[2]+')">'+p[0]+'</button>').join('');
$('#evsel').innerHTML=EVS.map((n,i)=>i&&i<EVS.length-1?'<option value="'+i+'">'+n+'</option>':'').join('');
$('#stMod').innerHTML=Object.keys(STM).filter(k=>k!=='motors').map(k=>'<option value="'+k+'">'+STM[k]+'</option>').join('');
}
function man(i){const p=+$('#mparam').value||0;cmd('maneuver',i,MANP.includes(i)?String(p):'')}
function drive(l,r){const s=$('#dspd').value/100;api('/api/drive',{l:+(l*s).toFixed(2),r:+(r*s).toFixed(2),ms:+$('#dms').value})}

function renderState(s){
const lite=s.variant==='lite';document.body.classList.toggle('lite',lite);$('#variant').textContent=lite?'Lite':'Full';
const k=(s.state||'').toLowerCase().replace(/[^a-z]/g,'');
const cur=s.pranks.find(p=>p.name===s.currentPrank);
rows($('#stateRows'),[['Состояние',STATES[k]||s.state],['Сейчас',cur?cur.title:(s.currentPrank||'ничего')],['Следующая проказа',s.nextPrankInMs?'через '+mmss(s.nextPrankInMs):'не запланирована'],['Хозяин рядом',yn(s.ownerHere)],['Тихие часы',yn(s.quietHours)],['Добрый период',yn(s.honeymoon)],['Работает',mmss(s.uptimeMs)],['Память свободна',Math.round(s.heap/1024)+' КБ']]);
const m=s.mood;[m.boredom,m.grudge,m.boldness,m.fatigue].forEach((v,i)=>{$('#m'+i).style.width=v+'%';$('#m'+i+'v').textContent=Math.round(v)});
$('#film').checked=!!s.filmMode;
const w=s.wifi,b=s.battery;
$('#chips').innerHTML=chip(w.up?'Wi-Fi '+w.ip:(w.ap?'Точка '+w.apSsid+' '+w.ip:'Wi-Fi нет'),w.up?'ok':(w.ap?'':'bad'))+chip(s.time.valid?'Время '+String(s.time.hour).padStart(2,'0')+':xx':'Время неизвестно',s.time.valid?'ok':'')+chip(b.present===false?'Батареи нет':'Батарея '+b.pct+'%'+(b.charging?' зарядка':''),b.present!==false&&b.pct<20?'bad':'')+(s.filmMode?chip('Съёмка','ok'):'')+(s.packNewYear?chip('Новый год','acc'):'');
$('#fw').textContent=s.fw;
const key=s.pranks.map(p=>p.name).join(',');
if(key!==pranksBuilt){pranksBuilt=key;$('#prankList').innerHTML=s.pranks.map(p=>'<div class="prank" id="p_'+p.name+'"><div class="t"><div><b>'+p.title+'</b><small class="i"></small></div><button class="b" onclick="api(\'/api/prank/run\',{name:\''+p.name+'\'})">Запустить</button></div><div class="bar"><i></i></div></div>').join('')}
s.pranks.forEach(p=>{const e=document.getElementById('p_'+p.name);if(!e)return;e.classList.toggle('off',!p.available);e.querySelector('.bar i').style.width=Math.round(p.learned*100)+'%';e.querySelector('.i').textContent=p.name+' · запусков '+p.runs+', реакций '+p.reactions+(p.lastRun?' · '+ago(s.uptimeMs-p.lastRun):'')+(p.available?'':' · сейчас недоступна')+(p.name===s.currentPrank?' · идёт сейчас':'')});
}
async function pollState(){const s=await api('/api/state');if(s)renderState(s);if(!sounds){sounds=await api('/api/sounds');if(sounds)sounds.forEach((x,i)=>{const b=$('#snd'+(i+1));if(b&&!x.wav)b.title='нет wav, будет пищалка'})}}
function f1(v){return(+v).toFixed(2)}
async function pollSensors(){const s=await api('/api/sensors');if(!s)return;const lite=document.body.classList.contains('lite');
rows($('#sensRows'),[['Ускорение x / y / z, g',f1(s.ax)+' / '+f1(s.ay)+' / '+f1(s.az)],['Гироскоп x / y / z, °/с',f1(s.gx)+' / '+f1(s.gy)+' / '+f1(s.gz)],['Направление, °',f1(s.heading)],['Наклон / крен, °',f1(s.pitch)+' / '+f1(s.roll)],['Неподвижен',yn(s.still)],['Падает / перевёрнут',yn(s.freeFall)+' / '+yn(s.flipped)],['Поднят / трясут',yn(s.lifted)+' / '+yn(s.shaking)],['Дальномер, мм',s.tofMm>=8190?'пусто':s.tofMm+(s.objectAhead?' (предмет)':'')],lite?null:['Край слева / справа / сзади',s.cliffRaw.map((v,i)=>v+(s.cliff[i]?'!':'')).join(' / ')],lite?null:['Порог края сейчас',s.cliffThresholdNow.map(v=>v||'нет').join(' / ')+(s.cliffFault?' · датчикам края нельзя верить, колёса стоят':'')],['Последняя калибровка',s.calNote||'не запускалась'],['Касание голова / спина / нос',s.touchRaw.map((v,i)=>v+(s.touch[i]?'!':'')).join(' / ')],['Микрофон, огибающая / пик',s.micEnvelope+' / '+s.micPeak+(s.talking?' (речь)':'')],['Радар',s.radarOk?(s.ownerPresent?'хозяин '+s.ownerDistCm+' см'+(s.ownerMoving?', движется':', сидит')+', энергия '+s.ownerEnergy:'никого'):'нет ответа'],['Батарея',s.batteryPresent?f1(s.vbat)+' В, '+s.battPct+'%'+(s.charging?', зарядка':''):'нет батареи'],['Кнопка выключения',yn(s.fakeButton)],lite?null:['Моторы работают',yn(s.motorsBusy)]].filter(Boolean));}

async function loadSettings(){const s=await api('/api/settings');
if(!s||s.ok===false){if(!settingsOk)$('#saveBtn').disabled=true;toast('Настройки не загрузились, открой вкладку ещё раз');return}
settingsOk=true;$('#saveBtn').disabled=false;
for(const k in s){const e=document.getElementById(k);if(!e)continue;if(e.type==='checkbox')e.checked=!!s[k];else if(k==='volume')e.value=Math.round(s[k]*100);else e.value=s[k]}
$('#volv').textContent=Math.round(s.volume*100)+'%';
for(let i=0;i<3;i++)$('#cliff'+i).value=s.cliffThreshold[i];
$('#wifiNote').textContent=s.wifiConnected?'Подключён к '+s.wifiSsid+', адрес '+s.ip:'Если при включении сеть недоступна, робот через полминуты поднимает точку '+s.apSsid+'. Пароль у неё тот же, что у этой панели.';}
async function saveSettings(){if(!settingsOk){toast('Сначала дождись загрузки настроек');return}const b={};
['toxicity','quietEnabled','quietFrom','quietTo','tzOffsetHours','soundEnabled','wheelsEnabled','packNewYear','honeymoonMin','sleepAfterMin','deepSleepAfterMin','wifiSsid','wifiPass','hostname','touchThresholdPct'].forEach(k=>{const e=document.getElementById(k);if(e.type==='checkbox')b[k]=e.checked;else if(e.type==='number'||e.tagName==='SELECT'){if(e.value!=='')b[k]=+e.value}else b[k]=e.value});
b.volume=$('#volume').value/100;b.cliffThreshold=[0,1,2].map(i=>+$('#cliff'+i).value||0);
const r=await api('/api/settings',b);if(r&&r.ok!==false)loadSettings();}

function upload(url,inputId){const f=document.getElementById(inputId).files[0];if(!f){toast('Выбери файл');return}
const fd=new FormData();fd.append('file',f,f.name);const x=new XMLHttpRequest();x.open('POST',url);x.setRequestHeader('X-Troll','1');
x.upload.onprogress=e=>{if(e.lengthComputable)$('#upBar').style.width=Math.round(e.loaded*100/e.total)+'%'};
x.onload=()=>{if(x.status===200){$('#upMsg').textContent='Записано, робот перезагружается…';setTimeout(()=>location.reload(),8000)}else $('#upMsg').textContent='Ошибка: '+x.responseText};
x.onerror=()=>{$('#upMsg').textContent='Связь оборвалась'};$('#upMsg').textContent='Загрузка '+f.name+'…';x.send(fd)}

async function stateLoop(){try{if(!document.hidden)await pollState()}catch(e){}setTimeout(stateLoop,1000)}
async function sensLoop(){try{if(tab==='sensors'&&!document.hidden)await pollSensors()}catch(e){}setTimeout(sensLoop,500)}
buildButtons();stateLoop();sensLoop();
</script></body></html>
)HTML";

}  // namespace troll
