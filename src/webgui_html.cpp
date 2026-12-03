// The single-page front-end for the web GUI, embedded as a C string.
const char* kIndexHtml = R"HTML(<!doctype html>
<html lang="vi">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>UnityTL - Việt hóa game</title>
<style>
  :root{--bg:#1e1f26;--panel:#272a33;--panel2:#2f333e;--line:#3b4150;--fg:#e6e8ee;--mut:#9aa3b2;
        --acc:#4f8cff;--ok:#3ad07a;--warn:#ffb648;--err:#ff6b6b;}
  *{box-sizing:border-box}
  body{margin:0;background:var(--bg);color:var(--fg);font:14px/1.45 system-ui,Segoe UI,Roboto,sans-serif}
  h1{font-size:16px;margin:0}
  header{display:flex;gap:10px;align-items:center;padding:10px 14px;background:var(--panel);border-bottom:1px solid var(--line)}
  header .badge{font-size:12px;color:var(--mut)}
  .row{display:flex;gap:8px;align-items:center;flex-wrap:wrap}
  main{display:grid;grid-template-columns:380px 1fr;gap:12px;padding:12px}
  .panel{background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:12px}
  .panel h2{font-size:13px;color:var(--mut);margin:0 0 8px;text-transform:uppercase;letter-spacing:.04em}
  input,select,textarea,button{font:inherit;color:var(--fg)}
  input[type=text],input[type=number],select,textarea{background:var(--panel2);border:1px solid var(--line);
        border-radius:6px;padding:6px 8px;width:100%}
  textarea{resize:vertical}
  button{background:var(--panel2);border:1px solid var(--line);border-radius:6px;padding:7px 10px;cursor:pointer}
  button:hover{border-color:var(--acc)}
  button.primary{background:var(--acc);border-color:var(--acc);color:#fff;font-weight:600}
  button.danger{border-color:var(--err);color:var(--err)}
  button:disabled{opacity:.45;cursor:not-allowed}
  .full{width:100%}
  .stack>*{margin-bottom:8px}
  .stack>*:last-child{margin-bottom:0}
  .mut{color:var(--mut)}
  .ok{color:var(--ok)}.warn{color:var(--warn)}.err{color:var(--err)}
  table{width:100%;border-collapse:collapse}
  th,td{text-align:left;padding:5px 8px;border-bottom:1px solid var(--line);vertical-align:top}
  th{position:sticky;top:0;background:var(--panel);color:var(--mut);font-weight:600;font-size:12px}
  tr:hover td{background:var(--panel2)}
  .tbl-wrap{max-height:52vh;overflow:auto;border:1px solid var(--line);border-radius:8px}
  td.en,td.vi{white-space:pre-wrap;max-width:420px;overflow-wrap:anywhere}
  td.key{color:var(--mut);font-size:12px;max-width:170px;overflow-wrap:anywhere}
  .vi-edit{width:100%;min-height:28px}
  #log{background:#14151a;border:1px solid var(--line);border-radius:8px;padding:8px;height:150px;overflow:auto;
       font:12px/1.4 ui-monospace,Consolas,monospace;white-space:pre-wrap}
  .pill{display:inline-block;padding:2px 8px;border-radius:999px;font-size:12px;border:1px solid var(--line)}
  .src{border:1px solid var(--line);border-radius:6px;padding:6px 8px;margin-bottom:6px}
  .progress{height:6px;background:var(--panel2);border-radius:3px;overflow:hidden}
  .progress>div{height:100%;background:var(--acc);width:0}
  .grow{flex:1}
  details summary{cursor:pointer;color:var(--mut)}
  .hint{font-size:12px;color:var(--mut)}
  .modal-bg{position:fixed;inset:0;background:rgba(0,0,0,.5);display:none;align-items:center;justify-content:center}
  .modal{background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:16px;max-width:520px;width:90%}
</style>
</head>
<body>
<header>
  <h1>UnityTL</h1>
  <span class="badge">Việt hóa game — không mod/hook</span>
  <span id="jobBadge" class="badge"></span>
  <div class="grow"></div>
  <span id="engineBadge" class="badge"></span>
</header>

<div class="row" style="padding:0 14px 10px;gap:8px">
  <input type="text" id="path" placeholder="Đường dẫn thư mục game (Unity / GameMaker / Godot / Ren'Py / Unreal)" class="grow"
         onkeydown="if(event.key==='Enter'){event.preventDefault();openGame();}">
  <button class="primary" onclick="openGame()">Mở game</button>
</div>

<main>
  <!-- left column -->
  <div class="stack">
    <div class="panel stack" id="actions">
      <h2>Thao tác</h2>
      <div id="gameInfo" class="mut">Chưa mở game.</div>
      <button class="full" onclick="post('/api/scan')" data-need>Quét lại game</button>
      <button class="full primary" onclick="translate('untranslated')" data-need data-tr>Dịch các dòng chưa dịch</button>
      <button class="full" onclick="confirmAll()" data-need data-tr>Dịch lại TẤT CẢ</button>
      <button class="full primary" style="padding:10px" onclick="post('/api/inject')" data-need>GHI VÀO GAME</button>
      <button class="full" id="btnCulture" onclick="post('/api/unreal-culture')" style="display:none" data-need>Ép Culture=vi</button>
      <button class="full" onclick="confirmRestore()" data-need>Khôi phục file gốc</button>
      <button class="full" onclick="post('/api/gamelog')" data-need>Xem log game</button>
      <button class="full" onclick="openGlossary()" data-need>Sửa bảng thuật ngữ</button>
      <div class="row">
        <a id="btnExport" class="full" href="/api/export.csv" download="unitytl.csv" style="flex:1"><button class="full" data-need>Xuất CSV</button></a>
        <button class="full" style="flex:1" onclick="document.getElementById('csvFile').click()" data-need>Nhập CSV</button>
        <input type="file" id="csvFile" accept=".csv" style="display:none" onchange="importCsv(this)">
      </div>
      <button class="full" onclick="post('/api/probe')" data-need>Dò file tìm chữ (probe)</button>
      <button class="full danger" id="btnStop" onclick="post('/api/stop')" style="display:none">DỪNG</button>
      <div id="jobProgress" style="display:none">
        <div class="progress"><div id="jobBar"></div></div>
        <div class="hint" id="jobText"></div>
      </div>
    </div>

    <div class="panel stack" id="gmPanel" style="display:none">
      <h2>Font GameMaker</h2>
      <div class="hint">Font Windows/hệ thống vẽ chữ có dấu còn thiếu vào data.win.</div>
      <label class="mut">Font có dấu</label>
      <input type="text" id="gmFont">
      <label class="mut">Font pixel (không khử răng cưa)</label>
      <input type="text" id="gmPixelFont">
      <label><input type="checkbox" id="gmFold3"> Viết ạ..ỹ bằng mã 2 byte (game crash với UTF-8 3 byte)</label>
      <button onclick="saveGmFont()">Lưu</button>
    </div>

    <div class="panel stack">
      <h2>Công cụ dịch</h2>
      <select id="engine" onchange="saveEngine()">
        <option value="0">Google (online)</option>
        <option value="1">Model local (GPU)</option>
      </select>
      <div id="localBox" style="display:none" class="stack">
        <div class="row">
          <span id="modelStatus" class="pill">Model: chưa chạy</span>
          <button id="btnServer" onclick="toggleServer()">Bật model</button>
        </div>
        <label class="hint"><input type="checkbox" id="ctx" onchange="saveEngine()"> Dịch theo ngữ cảnh (đưa 3 câu trước làm ngữ cảnh — hội thoại mượt hơn, chậm hơn chút)</label>
        <div id="modelMissingBox" style="display:none">
          <div class="warn">Chưa có model trên máy.</div>
          <button class="full" onclick="post('/api/model-check')">Tải model...</button>
        </div>
        <div id="planBox" style="display:none" class="stack">
          <div class="hint" id="planNote"></div>
          <div class="err" id="planError"></div>
          <div id="planItems" class="hint"></div>
          <div class="progress"><div id="dlBar"></div></div>
          <div class="hint" id="dlText"></div>
          <button class="full primary" id="btnDownload" onclick="post('/api/model-download')">Tải xuống</button>
        </div>
        <details>
          <summary>Đường dẫn model</summary>
          <div class="stack" style="margin-top:8px">
            <label class="mut">llama-server</label><input type="text" id="serverExe">
            <label class="mut">File model .gguf</label><input type="text" id="model">
            <label class="mut">Cổng</label><input type="number" id="port" style="width:120px">
            <button onclick="saveEngine()">Lưu</button>
            <button onclick="post('/api/model-check')">Tải lại / kiểm tra model</button>
          </div>
        </details>
      </div>
    </div>

    <div class="panel" id="sourcesPanel" style="display:none">
      <h2>Nguồn chữ tìm thấy</h2>
      <div id="sources"></div>
    </div>
  </div>

  <!-- right column -->
  <div class="stack">
    <div class="panel stack">
      <div class="row">
        <select id="filter" style="width:190px" onchange="loadEntries(0)">
          <option value="0">Tất cả</option>
          <option value="1">Chưa dịch</option>
          <option value="2">Đã dịch</option>
          <option value="3">Lỗi tag</option>
          <option value="4">Nghi chưa dịch (trùng gốc)</option>
          <option value="5">Dài bất thường</option>
          <option value="6">Dịch không nhất quán</option>
        </select>
        <button onclick="runQA()" title="Đếm lỗi chất lượng">QA</button>
        <button onclick="openConsistency()" title="Gộp các cách dịch khác nhau của cùng câu gốc">Đồng nhất</button>
        <input type="text" id="search" class="grow" placeholder="Tìm trong bản gốc / bản dịch / key..." oninput="searchDebounced()">
        <button id="btnTrRows" onclick="translateRows()" style="display:none" data-tr>Dịch các dòng đang lọc</button>
        <button onclick="toggleReplace()" title="Tìm &amp; thay thế trong bản dịch">Tìm/Thay</button>
      </div>
      <div id="qaBar" class="row" style="display:none;gap:6px;flex-wrap:wrap"></div>
      <div id="replaceBar" class="row" style="display:none;gap:8px">
        <input type="text" id="rfFind" class="grow" placeholder="Tìm (trong bản dịch)...">
        <input type="text" id="rfRepl" class="grow" placeholder="Thay bằng...">
        <label class="hint" style="white-space:nowrap"><input type="checkbox" id="rfCase" checked> phân biệt hoa/thường</label>
        <label class="hint" style="white-space:nowrap"><input type="checkbox" id="rfScope"> chỉ dòng đang lọc</label>
        <button onclick="doReplace(true)">Xem trước</button>
        <button class="primary" onclick="doReplace(false)">Thay tất cả</button>
        <span id="rfInfo" class="hint"></span>
      </div>
      <div class="tbl-wrap">
        <table>
          <thead><tr><th>Key</th><th>Bản gốc</th><th>Bản dịch</th></tr></thead>
          <tbody id="rows"></tbody>
        </table>
      </div>
      <div class="row">
        <button onclick="page(-1)">‹ Trước</button>
        <span id="pageInfo" class="mut"></span>
        <button onclick="page(1)">Sau ›</button>
      </div>
    </div>
    <div class="panel">
      <h2>Nhật ký</h2>
      <div id="log"></div>
    </div>
  </div>
</main>

<div class="modal-bg" id="modalBg"><div class="modal"><div id="modalText"></div>
  <div class="row" style="margin-top:12px;justify-content:flex-end">
    <button onclick="closeModal()">Thôi</button>
    <button class="primary" id="modalOk">Đồng ý</button>
  </div></div></div>

<script>
let S={};            // last state
let logNext=0;
let offset=0, pageSize=200, lastTotal=0;
const $=id=>document.getElementById(id);

async function api(path,body){
  const opt=body?{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)}:{};
  const r=await fetch(path,opt); return r.json();
}
function post(path,body){ return api(path,body||{}).then(applyState); }

function openGame(){
  const p=$('path').value.trim();
  if(!p)return;
  $('gameInfo').textContent='Đang mở: '+p+' ...';
  api('/api/open',{path:p}).then(s=>{applyState(s);loadEntries(0);})
    .catch(e=>{$('gameInfo').innerHTML='<span class="err">Lỗi gọi API: '+e+'</span>';});
}
function translate(mode){ post('/api/translate',{mode}); }
function translateRows(){
  const ids=[...document.querySelectorAll('#rows tr')].map(tr=>+tr.dataset.i);
  post('/api/translate',{mode:'rows',rows:ids});
}
function toggleReplace(){ const b=$('replaceBar'); b.style.display=b.style.display==='none'?'flex':'none'; if(b.style.display!=='none')$('rfFind').focus(); }
function gotoFilter(f){ $('filter').value=f; loadEntries(0); }
async function runQA(){
  const q=await api('/api/qa');
  const chip=(label,n,f,cls)=>n>0?`<span class="pill ${cls}" style="cursor:pointer" onclick="gotoFilter(${f})">${label}: ${n}</span>`:`<span class="pill mut">${label}: 0</span>`;
  $('qaBar').innerHTML =
    `<span class="pill">Đã dịch: ${q.translated}</span>`+
    chip('Lỗi tag',q.tag,3,'err')+
    chip('Nghi chưa dịch',q.copy,4,'warn')+
    chip('Dài bất thường',q.length,5,'warn')+
    chip('Không nhất quán',q.inconsistent,6,'warn');
  $('qaBar').style.display='flex';
}
async function doReplace(preview){
  const find=$('rfFind').value; if(!find){ $('rfInfo').textContent='Nhập chuỗi cần tìm.'; return; }
  const body={find, replace:$('rfRepl').value, caseSensitive:$('rfCase').checked, preview};
  if($('rfScope').checked){ body.rows=[...document.querySelectorAll('#rows tr')].map(tr=>+tr.dataset.i); }
  const j=await api('/api/replace',body);
  if(preview){ $('rfInfo').textContent=`Sẽ thay ${j.occurrences} chỗ trong ${j.changed} dòng.`; }
  else { $('rfInfo').innerHTML=`<span class="ok">Đã thay ${j.occurrences} chỗ / ${j.changed} dòng.</span>`; loadEntries(); refreshState(); }
}
function saveEngine(){
  post('/api/engine',{engine:+$('engine').value,port:+$('port').value,context:$('ctx')?$('ctx').checked:true,serverExe:$('serverExe').value,model:$('model').value});
}
async function importCsv(inp){
  const f=inp.files[0]; if(!f)return; const text=await f.text(); inp.value='';
  const j=await api('/api/import',{csv:text});
  alert(j.ok?`Nhập xong: cập nhật ${j.changed} dòng (bỏ qua ${j.skipped}).`:'Nhập lỗi.');
  loadEntries(); refreshState();
}
function saveGmFont(){ post('/api/gmfont',{gmFont:$('gmFont').value,gmPixelFont:$('gmPixelFont').value,gmFold3:$('gmFold3').checked}); }
function toggleServer(){ post(S.serverRunning?'/api/server-stop':'/api/server-start'); }

function confirmAll(){ modal('Dịch lại toàn bộ sẽ ghi đè cả những dòng bạn đã sửa tay. Tiếp tục?',()=>translate('all')); }
function confirmRestore(){ modal('Chép đè các file .bak (bản gốc) lên file game. Bản dịch vẫn được giữ trong _unitytl.json.',()=>post('/api/restore')); }
function modal(text,ok){ $('modalText').textContent=text; $('modalBg').style.display='flex';
  $('modalOk').style.display=''; $('modalOk').textContent='Đồng ý'; $('modalOk').onclick=()=>{closeModal();ok();}; }
async function openConsistency(){
  const j=await api('/api/consistency');
  const wrap=document.createElement('div');
  wrap.innerHTML=`<b>Đồng nhất cách dịch</b> <span class="hint">${j.groups.length}/${j.totalGroups} nhóm cùng câu gốc nhưng dịch khác nhau. Bấm một bản dịch để áp cho cả nhóm.</span>`;
  const list=document.createElement('div'); list.style.maxHeight='55vh'; list.style.overflow='auto'; list.style.marginTop='8px';
  if(!j.groups.length){ const e=document.createElement('div'); e.className='mut'; e.textContent='Không có nhóm nào — cách dịch đã nhất quán.'; list.appendChild(e); }
  for(const g of j.groups){
    const row=document.createElement('div'); row.className='src';
    const en=document.createElement('div'); en.className='mut'; en.style.marginBottom='4px'; en.textContent='EN: '+g.en; row.appendChild(en);
    const vr=document.createElement('div'); vr.className='row'; vr.style.gap='6px'; vr.style.flexWrap='wrap';
    for(const v of g.variants){
      const b=document.createElement('button'); b.textContent=`${v.vi}  (${v.count})`;
      b.onclick=async()=>{ await api('/api/consistency-apply',{en:g.en,vi:v.vi}); row.remove(); loadEntries(); };
      vr.appendChild(b);
    }
    row.appendChild(vr); list.appendChild(row);
  }
  wrap.appendChild(list);
  $('modalText').innerHTML=''; $('modalText').appendChild(wrap);
  $('modalBg').style.display='flex';
  $('modalOk').style.display=''; $('modalOk').textContent='Đóng'; $('modalOk').onclick=()=>{ closeModal(); refreshState(); };
}
function closeModal(){ $('modalBg').style.display='none'; }

let searchTimer=null;
function searchDebounced(){ clearTimeout(searchTimer); searchTimer=setTimeout(()=>loadEntries(0),250); }
function page(d){ offset=Math.max(0,offset+d*pageSize); if(offset>=lastTotal)offset=Math.max(0,offset-pageSize); loadEntries(offset); }

async function loadEntries(off){
  if(!S.opened)return; offset=off??offset;
  const f=$('filter').value, q=encodeURIComponent($('search').value);
  const j=await api(`/api/entries?filter=${f}&search=${q}&offset=${offset}&limit=${pageSize}`);
  lastTotal=j.total;
  const tb=$('rows'); tb.innerHTML='';
  for(const e of j.rows){
    const tr=document.createElement('tr'); tr.dataset.i=e.i;
    const k=document.createElement('td'); k.className='key'; k.textContent=e.key;
    const en=document.createElement('td'); en.className='en'; en.textContent=e.en;
    const vd=document.createElement('td'); vd.className='vi';
    const ta=document.createElement('textarea'); ta.className='vi-edit'; ta.rows=1; ta.value=e.vi;
    if(e.err) ta.style.borderColor='var(--err)';
    ta.onchange=()=>api('/api/entry',{i:e.i,vi:ta.value}).then(()=>refreshState());
    vd.appendChild(ta);
    tr.append(k,en,vd); tb.appendChild(tr);
  }
  $('pageInfo').textContent=`${lastTotal?offset+1:0}–${Math.min(offset+pageSize,lastTotal)} / ${lastTotal}`;
  $('btnTrRows').style.display=$('search').value?'':'none';
}

function human(b){ b=+b; if(b>=1<<30)return (b/1073741824).toFixed(2)+' GB'; return (b/1048576).toFixed(0)+' MB'; }

function applyState(s){
  S=s;
  // path
  if(document.activeElement!==$('path') && s.path && !$('path').value) $('path').value=s.path;
  // job
  $('jobBadge').textContent=s.busy?('⏳ '+s.jobName+(s.total?` ${s.done}/${s.total}`:'')):'';
  $('btnStop').style.display=s.busy?'':'none';
  const jp=$('jobProgress'); jp.style.display=(s.busy&&s.total)?'':'none';
  if(s.busy&&s.total){ $('jobBar').style.width=(100*s.done/s.total)+'%'; $('jobText').textContent=`${s.done}/${s.total}`; }
  document.querySelectorAll('[data-need]').forEach(b=>b.disabled=!s.opened||s.busy);
  const trDis=s.busy||(s.engine==1&&!s.serverReady);
  document.querySelectorAll('[data-tr]').forEach(b=>b.disabled=!s.opened||trDis);

  // engine
  $('engine').value=s.engine; $('port').value=s.port; if($('ctx'))$('ctx').checked=!!s.context; 
  if(document.activeElement!==$('serverExe')) $('serverExe').value=s.serverExe||'';
  if(document.activeElement!==$('model')) $('model').value=s.model||'';
  $('localBox').style.display=s.engine==1?'':'none';
  $('engineBadge').textContent=s.engine==1?('Model: '+(s.serverReady?'đang chạy':(s.serverRunning?'đang nạp...':'chưa chạy'))):'Google';
  const ms=$('modelStatus');
  ms.textContent='Model: '+(s.serverReady?'đang chạy':(s.serverRunning?'đang nạp...':'chưa chạy'));
  ms.className='pill '+(s.serverReady?'ok':(s.serverRunning?'warn':''));
  $('btnServer').textContent=s.serverRunning?'Tắt model':'Bật model';
  $('btnServer').disabled=s.modelMissing&&!s.serverRunning;
  $('modelMissingBox').style.display=(s.modelMissing&&!s.serverReady)?'':'none';

  // plan
  if(s.plan){
    $('planBox').style.display='';
    $('planNote').textContent=s.plan.note||'';
    $('planError').textContent=s.plan.error||'';
    $('planItems').innerHTML=(s.plan.items||[]).map(i=>`${i.file} — ${human(i.size)}`).join('<br>');
    $('btnDownload').disabled=!!s.plan.error||s.busy;
    const dt=+s.plan.dlTotal||+s.plan.total||0, dd=+s.plan.dlDone||0;
    $('dlBar').style.width=(dt?100*dd/dt:0)+'%';
    $('dlText').textContent=dt?`${human(dd)} / ${human(dt)}`:'';
  } else $('planBox').style.display='none';

  // game info
  if(s.opened){
    $('gameInfo').innerHTML=`<b>${s.name}</b><br>Đã dịch ${s.translated} / ${s.entryCount} dòng`;
    $('gmPanel').style.display=s.gm?'':'none';
    if(s.gm){ if(document.activeElement!==$('gmFont'))$('gmFont').value=s.gmFont;
      if(document.activeElement!==$('gmPixelFont'))$('gmPixelFont').value=s.gmPixelFont; $('gmFold3').checked=s.gmFold3; }
    $('btnCulture').style.display=s.unreal?'':'none';
    if(s.unreal)$('btnCulture').textContent=s.cultureForced?'Đã ép Culture=vi (bấm lại nếu cần)':'Ép Culture=vi (bắt buộc)';
    renderSources(s.sources||[]);
    $('sourcesPanel').style.display='';
  } else { $('gameInfo').textContent='Chưa mở game.'; $('sourcesPanel').style.display='none'; }
}

function renderSources(srcs){
  const box=$('sources'); box.innerHTML='';
  for(const s of srcs){
    const d=document.createElement('div'); d.className='src';
    const top=document.createElement('label'); top.style.display='flex'; top.style.gap='6px';
    const cb=document.createElement('input'); cb.type='checkbox'; cb.checked=s.enabled;
    cb.onchange=()=>saveSources();
    cb.dataset.i=s.i;
    const t=document.createElement('span'); t.innerHTML=`${s.label} <span class="mut">(${s.count} dòng)</span>`;
    top.append(cb,t); d.appendChild(top);
    if(s.hasLang){
      const sel=document.createElement('select'); sel.style.marginTop='4px'; sel.dataset.lang=s.i;
      for(const o of s.options){ const op=document.createElement('option'); op.value=o; op.textContent='Ngôn ngữ gốc: '+o;
        if(o===s.chosen)op.selected=true; sel.appendChild(op); }
      sel.onchange=()=>saveSources();
      d.appendChild(sel);
    }
    box.appendChild(d);
  }
}
function saveSources(){
  const out=[];
  document.querySelectorAll('#sources input[type=checkbox]').forEach(cb=>{
    const i=+cb.dataset.i; const sel=document.querySelector(`#sources select[data-lang="${i}"]`);
    out.push({i,enabled:cb.checked,chosen:sel?sel.value:''});
  });
  api('/api/sources',{sources:out}).then(s=>{applyState(s);
    // sources changed -> rescan needed
    post('/api/scan').then(()=>loadEntries(0));
  });
}

async function openGlossary(){
  const j=await api('/api/glossary');
  modalText.innerHTML='';
  const ta=document.createElement('textarea'); ta.style.width='100%'; ta.style.height='300px'; ta.value=j.text;
  $('modalText').innerHTML='<b>Bảng thuật ngữ (_unitytl_glossary.json)</b>';
  $('modalText').appendChild(ta); $('modalBg').style.display='flex';
  $('modalOk').onclick=()=>{ api('/api/glossary',{text:ta.value}).then(()=>closeModal()); };
}

async function refreshState(){ applyState(await api('/api/state')); }
async function pollLog(){
  const j=await api('/api/log?since='+logNext);
  if(j.lines.length){ const el=$('log');
    el.textContent+=(el.textContent?'\n':'')+j.lines.join('\n');
    el.scrollTop=el.scrollHeight; logNext=j.next; }
}
let lastEntryCount=-1, lastTranslated=-1, lastBusy=null;
async function tick(){
  const s=await api('/api/state'); applyState(s); pollLog();
  // auto-refresh table when counts change or a job just finished
  if(s.opened && (s.entryCount!==lastEntryCount || s.translated!==lastTranslated || (lastBusy&&!s.busy))){
    lastEntryCount=s.entryCount; lastTranslated=s.translated; loadEntries();
  }
  lastBusy=s.busy;
}
setInterval(tick,1200);
refreshState().then(()=>{ if(S.opened) loadEntries(0); });
</script>
</body>
</html>
)HTML";
