// The single-page front-end for the web GUI, embedded as a C string.
const char* kIndexHtml = R"HTML(<!doctype html>
<html lang="vi">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>UnityTL — Việt hóa game</title>
<link rel="preconnect" href="https://fonts.googleapis.com">
<link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>
<link href="https://fonts.googleapis.com/css2?family=Space+Mono:wght@400;700&family=IBM+Plex+Mono:wght@400;500;600&display=swap" rel="stylesheet">
<style>
  /* ---- Paper Dashboard: warm, analog, flat ---- */
  :root{
    --desk:#E7DCC6; --paper:#F0E6D3; --paper2:#E9DEC6; --field:#F7EFDC;
    --ink:#2C2416; --mut:#8C7F64; --line:#C4B59A; --line2:#D8CBB0;
    --amber:#D4A528; --amber-soft:#E7CC7A;
    --ok:#6E7F2E; --warn:#C08A1E; --err:#B04A2B;
  }
  *{box-sizing:border-box}
  html{background:var(--paper)}
  body{margin:0;width:100%;min-height:100vh;background:var(--paper);color:var(--ink);
       font:14px/1.5 'Space Mono','IBM Plex Mono',ui-monospace,Consolas,monospace;}
  /* subtle paper grain over everything */
  body::before{content:"";position:fixed;inset:0;pointer-events:none;z-index:9999;opacity:.045;mix-blend-mode:multiply;
    background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='140' height='140'%3E%3Cfilter id='n'%3E%3CfeTurbulence type='fractalNoise' baseFrequency='0.9' numOctaves='2' stitchTiles='stitch'/%3E%3C/filter%3E%3Crect width='100%25' height='100%25' filter='url(%23n)'/%3E%3C/svg%3E");}
  h1{font-size:19px;margin:0;font-weight:700;letter-spacing:.06em}
  header{display:flex;gap:12px;align-items:center;padding:16px 22px;border-bottom:2px solid var(--line)}
  header .logo{color:var(--ink)}
  header .badge{font-size:11px;color:var(--mut);letter-spacing:.14em;text-transform:uppercase}
  .row{display:flex;gap:8px;align-items:center;flex-wrap:wrap}
  main{display:grid;grid-template-columns:380px 1fr;gap:20px;padding:20px 22px}
  .panel{background:var(--paper);border:1px solid var(--line);border-radius:10px;padding:16px}
  .panel h2{font-size:11px;color:var(--mut);margin:0 0 12px;text-transform:uppercase;letter-spacing:.2em;
            padding-bottom:8px;border-bottom:1px solid var(--line2)}
  label{display:block;font-size:11px;letter-spacing:.12em;text-transform:uppercase;color:var(--mut)}
  input,select,textarea,button{font:inherit;color:var(--ink)}
  input[type=text],input[type=number],select,textarea{background:var(--field);border:1px solid var(--line);
        border-radius:5px;padding:7px 9px;width:100%}
  input:focus,select:focus,textarea:focus{outline:none;border-color:var(--amber)}
  textarea{resize:vertical}
  button{background:var(--paper2);border:1px solid var(--line);border-radius:5px;padding:8px 12px;cursor:pointer;
          letter-spacing:.04em;transition:border-color .12s,background .12s}
  button:hover{border-color:var(--amber);background:#EFE3C7}
  button.primary{background:var(--amber);border-color:#B98C1C;color:#2C2416;font-weight:700}
  button.primary:hover{background:#E3B738}
  button.danger{border-color:var(--err);color:var(--err);background:transparent}
  button:disabled{opacity:.4;cursor:not-allowed;filter:grayscale(.3)}
  .full{width:100%}
  .stack>*{margin-bottom:10px}
  .stack>*:last-child{margin-bottom:0}
  .mut{color:var(--mut)}
  .ok{color:var(--ok)}.warn{color:var(--warn)}.err{color:var(--err)}
  table{width:100%;border-collapse:collapse;table-layout:fixed}
  th,td{text-align:left;padding:7px 9px;border-bottom:1px solid var(--line2);vertical-align:top}
  th{position:sticky;top:0;background:var(--paper);color:var(--mut);font-weight:600;font-size:10px;
     text-transform:uppercase;letter-spacing:.14em;border-bottom:1px solid var(--line)}
  /* Key fixed; Bản gốc & Bản dịch chia đôi phần còn lại (bằng nhau) */
  th:nth-child(1){width:200px}
  th:nth-child(2),th:nth-child(3){width:calc((100% - 200px) / 2)}
  tr:hover td{background:#EBDFC5}
  .tbl-wrap{max-height:52vh;overflow:auto;border:1px solid var(--line);border-radius:8px;background:var(--paper)}
  td.en,td.vi{white-space:pre-wrap;overflow-wrap:anywhere}
  td.key{color:var(--mut);font-size:12px;overflow-wrap:anywhere}
  .vi-edit{width:100%;min-height:28px;background:var(--field)}
  #log{background:var(--paper2);border:1px solid var(--line);border-radius:8px;padding:10px;height:150px;overflow:auto;
       font:12px/1.5 'IBM Plex Mono',ui-monospace,Consolas,monospace;white-space:pre-wrap;color:#4A3F2A}
  .pill{display:inline-block;padding:3px 10px;border-radius:999px;font-size:10px;border:1px solid var(--line);
        text-transform:uppercase;letter-spacing:.1em;background:var(--field)}
  .pill.ok{color:var(--ok);border-color:var(--ok)}
  .pill.warn{color:var(--warn);border-color:var(--warn)}
  .pill.err{color:var(--err);border-color:var(--err)}
  .src{border:1px solid var(--line2);border-radius:6px;padding:8px 10px;margin-bottom:8px;background:var(--field)}
  .progress{height:8px;background:#DACBA8;border-radius:5px;overflow:hidden;border:1px solid var(--line2)}
  .progress>div{height:100%;background:var(--amber);width:0;transition:width .3s}
  .grow{flex:1}
  details summary{cursor:pointer;color:var(--mut);text-transform:uppercase;letter-spacing:.1em;font-size:11px}
  .hint{font-size:12px;color:var(--mut);line-height:1.45}
  .modal-bg{position:fixed;inset:0;background:rgba(44,36,22,.45);display:none;align-items:center;justify-content:center;z-index:50}
  .modal{background:var(--paper);border:1px solid var(--line);border-radius:10px;padding:20px;max-width:560px;width:90%;
         box-shadow:0 2px 0 var(--line)}
  ::-webkit-scrollbar{width:11px;height:11px}
  ::-webkit-scrollbar-thumb{background:var(--line);border-radius:6px;border:3px solid var(--paper)}
  ::-webkit-scrollbar-track{background:transparent}
  /* ---- compact widget mode (~400px, one column) ---- */
  body.compact main{display:none}
  #compactView{display:none;max-width:400px;margin:26px auto;padding:22px}
  body.compact #compactView{display:block}
  .big{font-size:34px;font-weight:700;letter-spacing:.02em;line-height:1.1}
  .big small{font-size:14px;color:var(--mut);font-weight:400}
  .cw-rule{border:0;border-top:1px solid var(--line2);margin:16px 0}
  .cw-stat{display:flex;justify-content:space-between;align-items:baseline;font-size:12px;padding:3px 0}
  .cw-stat b{font-size:16px}
  .cw-actions{display:flex;flex-direction:column;gap:8px}
</style>
</head>
<body>
<header>
  <svg class="logo" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round">
    <path d="M4 5c3-1 5.5-1 8 1 2.5-2 5-2 8-1v13c-3-1-5.5-1-8 1-2.5-2-5-2-8-1z"/>
    <path d="M12 7v12"/>
  </svg>
  <h1>UnityTL</h1>
  <span class="badge">Việt hóa game — không mod/hook</span>
  <span id="jobBadge" class="badge"></span>
  <div class="grow"></div>
  <span id="engineBadge" class="badge"></span>
  <button id="compactBtn" onclick="toggleCompact()" style="padding:5px 10px">Gọn</button>
</header>

<div class="row" style="padding:16px 22px 4px;gap:8px">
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
      <button class="full" onclick="translate('tagerr')" data-need data-tr title="Dịch lại những dòng bị mất/hỏng tag ({i}, &lt;color&gt;, {0}...). Bấm thêm lần nữa có thể cứu thêm vài dòng.">Dịch lại các dòng lỗi tag</button>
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
        <option value="2">Claude Code (lệnh claude)</option>
      </select>
      <div id="localBox" style="display:none" class="stack">
        <div class="row">
          <span id="modelStatus" class="pill">Model: chưa chạy</span>
          <button id="btnServer" onclick="toggleServer()">Bật model</button>
        </div>
        <label class="hint"><input type="checkbox" id="ctx" onchange="saveEngine()"> Dịch theo ngữ cảnh (đưa 3 câu trước làm ngữ cảnh — hội thoại mượt hơn nhưng chậm hơn nhiều: phải dịch từng câu một, tắt thì dịch 4 câu song song)</label>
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
          <option value="7">Mất in nghiêng (chỉ thẩm mỹ)</option>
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

<div id="compactView" class="panel"></div>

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
    chip('Không nhất quán',q.inconsistent,6,'warn')+
    chip('Mất in nghiêng',q.style,7,'mut');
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
  post('/api/engine',{engine:+$('engine').value,port:+$('port').value,context:$('ctx')?$('ctx').checked:false,serverExe:$('serverExe').value,model:$('model').value});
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
    if(e.err){ ta.style.borderColor='var(--err)'; ta.title='Thiếu/thừa tag, ngoặc hoặc có chữ lạ so với bản gốc — sẽ giữ tiếng Anh khi ghi.'; }
    ta.onchange=()=>api('/api/entry',{i:e.i,vi:ta.value}).then(()=>refreshState());
    vd.appendChild(ta);
    tr.append(k,en,vd); tb.appendChild(tr);
  }
  $('pageInfo').textContent=`${lastTotal?offset+1:0}–${Math.min(offset+pageSize,lastTotal)} / ${lastTotal}`;
  $('btnTrRows').style.display=($('search').value||f==='3'||f==='7')?'':'none';
}

function human(b){ b=+b; if(b>=1<<30)return (b/1073741824).toFixed(2)+' GB'; return (b/1048576).toFixed(0)+' MB'; }

function applyState(s){
  S=s;
  // path
  if(document.activeElement!==$('path') && s.path && !$('path').value) $('path').value=s.path;
  // job
  $('jobBadge').textContent=s.busy?('⏳ '+s.jobName+(s.total?` ${s.done}/${s.total}`:'')+(s.etaText?' · '+s.etaText:'')):'';
  $('btnStop').style.display=s.busy?'':'none';
  const jp=$('jobProgress'); jp.style.display=(s.busy&&s.total)?'':'none';
  if(s.busy&&s.total){ $('jobBar').style.width=(100*s.done/s.total)+'%'; $('jobText').textContent=`${s.done}/${s.total}`+(s.etaText?` — ${s.etaText}`:''); }
  document.querySelectorAll('[data-need]').forEach(b=>b.disabled=!s.opened||s.busy);
  const trDis=s.busy||(s.engine==1&&!s.serverReady);
  document.querySelectorAll('[data-tr]').forEach(b=>b.disabled=!s.opened||trDis);

  // engine
  $('engine').value=s.engine; $('port').value=s.port; if($('ctx'))$('ctx').checked=!!s.context; 
  if(document.activeElement!==$('serverExe')) $('serverExe').value=s.serverExe||'';
  if(document.activeElement!==$('model')) $('model').value=s.model||'';
  $('localBox').style.display=s.engine==1?'':'none';
  $('engineBadge').textContent=s.engine==1?('Model: '+(s.serverReady?'đang chạy':(s.serverRunning?'đang nạp...':'chưa chạy'))):s.engine==2?'Claude Code':'Google';
  const ms=$('modelStatus');
  ms.textContent='Model: '+(s.serverReady?'đang chạy':(s.serverRunning?'đang nạp...':'chưa chạy'));
  ms.className='pill '+(s.serverReady?'ok':(s.serverRunning?'warn':''));
  $('btnServer').textContent=s.serverRunning?'Tắt model':(s.serverReady?'(chạy ngoài app)':'Bật model');
  // a server we didn't start can't be stopped from here (we only kill our own process)
  $('btnServer').disabled=(s.modelMissing&&!s.serverRunning)||(s.serverReady&&!s.serverRunning);
  $('modelMissingBox').style.display=(s.modelMissing&&!s.serverReady)?'':'none';

  // plan
  if(s.plan){
    $('planBox').style.display='';
    $('planNote').textContent=s.plan.note||'';
    $('planError').textContent=s.plan.error||'';
    const items=s.plan.items||[], esc=v=>String(v||'').replace(/[&<>]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]));
    $('planItems').innerHTML=items.length
      ? items.map(i=>`${esc(i.file)} — ${human(i.size)} <span class="mut">(${esc(i.host)})</span>`).join('<br>')+
        `<br>Tổng: ${human(s.plan.total)}. Ổ đĩa còn trống: ${human(s.plan.free)}.<br>Lưu vào: ${esc(s.plan.root)}`+
        `<br>Kiểm tra SHA-256 sau khi tải. Bị ngắt giữa chừng thì lần sau tải tiếp.`
      : 'Đã có đủ model và llama.cpp, không cần tải gì.';
    $('btnDownload').style.display=items.length?'':'none';
    $('btnDownload').disabled=!!s.plan.error||s.busy;
    const dt=+s.plan.dlTotal||+s.plan.total||0, dd=+s.plan.dlDone||0;
    $('dlBar').style.width=(dt?100*dd/dt:0)+'%';
    $('dlText').textContent=dt?`${human(dd)} / ${human(dt)}`+(s.busy&&s.etaText?` — ${s.etaText}`:''):'';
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

// ---- compact widget (one-column ~400px dashboard) ----
let compact=false, qa=null, qaFor=-1;
function toggleCompact(){
  compact=!compact; document.body.classList.toggle('compact',compact);
  $('compactBtn').textContent=compact?'Đầy đủ':'Gọn';
  if(compact){ qaFor=-1; ensureQa(); renderCompact(); }
}
async function ensureQa(force){
  if(!S.opened){ qa=null; return; }
  if(force) qaFor=-1;
  if(qaFor===S.translated && qa) return;
  qaFor=S.translated; qa=await api('/api/qa'); if(compact) renderCompact();
}
function renderCompact(){
  const el=$('compactView'); if(!el) return;
  if(document.activeElement===$('cpath')) return;  // don't clobber typing
  const s=S; const esc=v=>(v||'').replace(/"/g,'&quot;');
  let h=`<label>Thư mục game</label>
    <div class="row" style="gap:8px;margin:6px 0 2px">
      <input type="text" id="cpath" class="grow" placeholder="Đường dẫn game..." value="${esc(s.path)}"
        onkeydown="if(event.key==='Enter'){$('path').value=this.value;openGame();}">
      <button class="primary" onclick="$('path').value=$('cpath').value;openGame()">Mở</button>
    </div>`;
  if(!s.opened){ el.innerHTML=h+`<hr class="cw-rule"><div class="hint">Nhập đường dẫn rồi bấm Mở để bắt đầu.</div>`; return; }
  const tot=s.entryCount||0, tr=s.translated||0, pct=tot?tr/tot:0;
  const c=2*Math.PI*52, off=c*(1-pct);
  h+=`<hr class="cw-rule"><div style="text-align:center">
     <div class="mut" style="text-transform:uppercase;letter-spacing:.14em;font-size:11px;margin-bottom:4px">${s.name||''}</div>
     <svg width="150" height="150" viewBox="0 0 140 140" style="display:block;margin:0 auto">
       <circle cx="70" cy="70" r="52" fill="none" stroke="#DACBA8" stroke-width="12"/>
       <circle cx="70" cy="70" r="52" fill="none" stroke="#D4A528" stroke-width="12" stroke-linecap="round"
         stroke-dasharray="${c.toFixed(1)}" stroke-dashoffset="${off.toFixed(1)}" transform="rotate(-90 70 70)"/>
       <text x="70" y="68" text-anchor="middle" font-size="28" font-weight="700" fill="#2C2416" font-family="'Space Mono',monospace">${Math.round(pct*100)}%</text>
       <text x="70" y="88" text-anchor="middle" font-size="9" fill="#8C7F64" letter-spacing="2">ĐÃ DỊ CH</text>
     </svg>
     <div class="big" style="margin-top:4px">${tr} <small>/ ${tot} dòng</small></div></div>`;
  if(s.busy){ h+=`<div class="progress" style="margin-top:14px"><div style="width:${s.total?100*s.done/s.total:0}%"></div></div>
     <div class="hint" style="text-align:center;margin-top:6px">${s.jobName} ${s.total?s.done+'/'+s.total:''}${s.etaText?' — '+s.etaText:''}</div>`; }
  if(qa){ const row=(l,n,cls)=>`<div class="cw-stat"><span class="mut">${l}</span><b class="${n>0?cls:'mut'}">${n}</b></div>`;
    h+=`<hr class="cw-rule">`+row('Lỗi tag',qa.tag,'err')+row('Nghi chưa dịch',qa.copy,'warn')+row('Dài bất thường',qa.length,'warn')+row('Không nhất quán',qa.inconsistent,'warn')+row('Mất in nghiêng',qa.style,'mut'); }
  h+=`<hr class="cw-rule"><div class="hint" style="margin-bottom:8px">Engine: ${s.engine==1?('Model local — '+(s.serverReady?'đang chạy':'chưa chạy')):s.engine==2?'Claude Code':'Google'}</div><div class="cw-actions">`;
  const trDis=(s.busy||(s.engine==1&&!s.serverReady))?'disabled':'';
  h+=`<button class="primary" ${trDis} onclick="translate('untranslated')">Dịch các dòng chưa dịch</button>`;
  h+=`<button ${s.busy?'disabled':''} onclick="post('/api/inject')">Ghi vào game</button>`;
  h+=`<button onclick="ensureQa(true)">Cập nhật QA</button>`;
  if(s.busy) h+=`<button class="danger" onclick="post('/api/stop')">DỪNG</button>`;
  el.innerHTML=h+`</div>`;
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
  if(compact){ ensureQa(); renderCompact(); }
}
setInterval(tick,1200);
refreshState().then(()=>{ if(S.opened) loadEntries(0); });
</script>
</body>
</html>
)HTML";
