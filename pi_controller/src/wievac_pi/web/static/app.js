const $=id=>document.getElementById(id);
let ws=null,csrf="",snapshot=null,selectedUid="";
const esc=v=>String(v??"—").replace(/[&<>"']/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
const n=(v,d=1)=>Number.isFinite(Number(v))?Number(v).toFixed(d):"—";
function toast(message){$("toast").textContent=message;$("toast").style.display="block";setTimeout(()=>$("toast").style.display="none",3500)}
function show(id){document.querySelectorAll(".view").forEach(x=>x.classList.toggle("active",x.id===id))}
$("tabs").onclick=e=>{if(e.target.dataset.view)show(e.target.dataset.view)};

function setOptions(id,nodes,multiple=false){
  const el=$(id),old=multiple?[...el.selectedOptions].map(x=>x.value):el.value;
  el.innerHTML=nodes.map(x=>`<option value="${esc(x.uid)}">${esc(x.label||x.uid)} — N${x.node_id}/Z${x.zone_id}</option>`).join("");
  if(multiple)[...el.options].forEach(x=>x.selected=old.includes(x.value));else if(nodes.some(x=>x.uid===old))el.value=old;
}
function counts(nodes,key,values){return values.map(v=>nodes.filter(x=>x[key]===v).length).join("/")}
function render(s){
  snapshot=s;const nodes=s.nodes||[];
  $("mode").textContent=s.mode+(s.manual_override?" (override)":"");
  $("pressure").textContent=s.pressure.level;
  $("node-counts").textContent=counts(nodes,"lifecycle",["ONLINE","STALE","OFFLINE"]);
  $("state-counts").textContent=counts(nodes,"inferred_state",["WATCH","EMERGENCY","RECOVERY"]);
  $("feature-pps").textContent=n(s.pressure.feature_pps,1);
  $("feature-bps").textContent=n(s.pressure.feature_bytes_per_second,0);
  $("drop-counts").textContent=`${s.counters.ingress_drops}/${s.counters.parser_errors}`;
  const grants=nodes.filter(x=>x.current_grant).length,alerts=nodes.filter(x=>x.active_alert).length;
  $("active-counts").textContent=`${alerts}/${grants}/${s.pending_commands.length}`;
  $("summary").textContent=`UDP ${s.ports.feature}/${s.ports.telemetry}/${s.ports.control} · ${nodes.length} ESP32-S3 đã định danh`;
  $("pressure-reasons").innerHTML=(s.pressure.reasons||[]).map(x=>`<li>${esc(x)}</li>`).join("");
  const defaults=s.defaults||{},security=defaults.security||{};
  $("defaults").innerHTML=(defaults.feature||[]).map(x=>`<tr><td>${esc(x.state)}</td><td>${x.base_hz} Hz</td><td>${x.granted_hz} Hz</td><td>${x.ttl_ms} ms</td><td>${esc(x.special)}</td></tr>`).join("");
  $("security-status").textContent=JSON.stringify(security,null,2);
  $("events").innerHTML=(s.events||[]).slice(-20).reverse().map(e=>`<li>${esc(e.time)} — ${esc(e.message)}</li>`).join("");
  $("unsafe-banner").classList.toggle("hidden",!s.unsafe_crc_only_control);
  $("nodes").innerHTML=nodes.map(x=>`<tr data-uid="${esc(x.uid)}" class="${esc(x.inferred_state)} ${esc(x.priority)}"><td>${esc(x.uid)}</td><td>${x.node_id}/Z${x.zone_id}</td><td>${esc(x.source_ip)} / ${esc(x.boot_id)}</td><td>${esc(x.lifecycle)} · ${n(x.last_seen_age_s,1)}s</td><td>${esc(x.reported_state)}/${esc(x.inferred_state)}</td><td>${esc(x.priority)}</td><td>${esc(x.latest_body_length)}/${esc(x.latest_total_length)}</td><td>${n((x.latest_health.desired_rate_x100||0)/100,1)}/${n((x.latest_health.generated_rate_x100||0)/100,1)}/${n((x.latest_health.sent_rate_x100||0)/100,1)}/${n(x.received_rate_x100/100,1)}</td><td>${x.sequence_gaps}/${x.duplicates}/${x.reorders}</td><td>${esc(x.rssi)}</td></tr>`).join("");
  ["target","grant-target","detail-uid"].forEach(id=>setOptions(id,nodes));
  setOptions("experiment-nodes",nodes,true);
  if(!selectedUid&&nodes[0])selectedUid=nodes[0].uid;
  if(nodes.some(x=>x.uid===selectedUid))$("detail-uid").value=selectedUid;
  renderDetail();
  $("zones").innerHTML=(s.zones||[]).map(z=>`<article class="${esc(z.state)}"><b>Zone ${z.zone_id}</b><span>${esc(z.state)}</span><small>${z.online}/${z.nodes} online · ${z.throughput_bytes} B tích lũy</small></article>`).join("");
  $("total-pps").textContent=n(s.pressure.total_pps,1);$("total-bps").textContent=n(s.pressure.total_bytes_per_second,0);
  $("loop-lag").textContent=n(s.pressure.event_loop_lag_ms,2)+" ms";
  $("storage-metric").textContent=`${s.storage.queue_depth}/${s.storage.drops}`;
  $("ack-metric").textContent=`${s.counters.ack_mismatch}/${s.counters.command_timeouts}`;
  const lat=s.latency||{}, reg=lat.pi_ingress_to_registry_analysis||{};
  $("latency-metric").textContent=`registry ${n(reg.p50,2)}/${n(reg.p95,2)}/${n(reg.p99,2)} ms; ACK ${n((lat.control_ack_rtt||{}).p95,2)} ms`;
  $("rf-warning").textContent=s.pressure.rf_inference;
  $("network-json").textContent=JSON.stringify({queues:s.queues,counters:s.counters,storage:s.storage},null,2);
  drawPressure(s.pressure_history||[]);
  $("pending").innerHTML=s.pending_commands.slice().reverse().map(p=>`<tr><td>${p.sequence}</td><td>${esc(p.uid||p.target_ip)}</td><td>${p.command_type}</td><td>${esc(p.state)}</td><td>${p.attempts}</td><td>${n(p.ack_rtt_ms,1)}</td><td>${esc(p.reason)}</td></tr>`).join("");
  $("experiments").innerHTML=(s.experiments||[]).slice().reverse().map(r=>`<tr><td>${esc(r.id)}</td><td>${esc(r.nodes.join(","))}</td><td>${r.scenario}/${esc(r.body_size)} B body</td><td>${r.progress}%</td><td>${esc(r.state)}</td><td><pre>${esc(JSON.stringify({result:r.result,cleanup:r.cleanup}))}</pre></td><td><button data-stop="${esc(r.id)}">Stop</button> ${(r.state==="COMPLETED_DIRTY"||r.state==="FAILED")?`<button data-recover="${esc(r.id)}">Retry cleanup</button>`:""} <button data-export="${esc(r.id)}">Export JSON</button></td></tr>`).join("");
}
$("nodes").onclick=e=>{const row=e.target.closest("tr");if(row){selectedUid=row.dataset.uid;$("detail-uid").value=selectedUid;renderDetail();show("node-detail")}};
$("detail-uid").onchange=e=>{selectedUid=e.target.value;renderDetail()};
function renderDetail(){
  if(!snapshot)return;const node=snapshot.nodes.find(x=>x.uid===selectedUid);if(!node)return;
  $("detail-summary").textContent=`${node.uid} · node ${node.node_id} · zone ${node.zone_id} · ${node.source_ip}\nstate ESP/Pi=${node.reported_state}/${node.inferred_state}; lifecycle=${node.lifecycle}; priority=${node.priority}\npacket body/total=${node.latest_body_length}/${node.latest_total_length}; FEATURE sample_count=${node.latest_sample_count}; SYN2 synthetic_value_count=${node.latest_synthetic_value_count}; schema=${node.latest_body_schema}\nauthorization=${node.feature_authorization}; effective limit=${node.effective_rate_limit_x100/100} Hz; generated/sendto/Pi=${node.generated}/${node.sendto_ok}/${node.packet_count}; gap/dup/reorder=${node.sequence_gaps}/${node.duplicates}/${node.reorders}; interarrival/jitter=${n(node.last_feature_interarrival_ms,2)}/${n(node.feature_interarrival_jitter_ms,2)} ms`;
  $("detail-grant").textContent=JSON.stringify({authorization_counters:{base:node.base_entitlement_received,watch_evidence:node.watch_evidence_received,emergency_bootstrap:node.bootstrap_received,grant_authorized:node.grant_authorized_received,fallback:node.fallback_received},alert:node.active_alert,grant:node.current_grant,health:node.latest_health},null,2);
  $("command-timeline").innerHTML=(node.command_timeline||[]).slice(-30).reverse().map(x=>`<li>#${x.sequence} type ${x.type}: ${esc(x.state)} · ${n(x.rtt_ms,1)} ms · ${esc(x.reason)}</li>`).join("");
  drawSeries(node.recent_series||[]);
}
function axes(ctx,w,h){ctx.clearRect(0,0,w,h);ctx.strokeStyle="#334b70";ctx.beginPath();ctx.moveTo(40,10);ctx.lineTo(40,h-25);ctx.lineTo(w-10,h-25);ctx.stroke()}
function line(ctx,values,color,min,max,w,h){if(values.length<2)return;ctx.strokeStyle=color;ctx.beginPath();values.forEach((v,i)=>{const x=40+i*(w-55)/(values.length-1),y=h-25-(Number(v)-min)*(h-40)/(max-min||1);i?ctx.lineTo(x,y):ctx.moveTo(x,y)});ctx.stroke()}
function drawSeries(series){
  const c=$("feature-chart"),ctx=c.getContext("2d"),vals=series.slice(-120),all=vals.flatMap(x=>[x.delta,x.std,x.sad].filter(Number.isFinite)),max=Math.max(1,...all),min=Math.min(0,...all);axes(ctx,c.width,c.height);line(ctx,vals.map(x=>x.delta),"#38bdf8",min,max,c.width,c.height);line(ctx,vals.map(x=>x.std),"#fbbf24",min,max,c.width,c.height);line(ctx,vals.map(x=>x.sad),"#fb7185",min,max,c.width,c.height);
  const s=$("size-chart"),sc=s.getContext("2d");axes(sc,s.width,s.height);line(sc,vals.map(x=>x.body||0),"#86efac",140,205,s.width,s.height);line(sc,vals.map(x=>x.total||0),"#c084fc",175,237,s.width,s.height);
}
function drawPressure(history){const c=$("pressure-chart"),ctx=c.getContext("2d"),v=history.slice(-120);axes(ctx,c.width,c.height);line(ctx,v.map(x=>x.pps),"#38bdf8",0,Math.max(1000,...v.map(x=>x.pps)),c.width,c.height);line(ctx,v.map(x=>x.lag_ms),"#fb7185",0,Math.max(100,...v.map(x=>x.lag_ms)),c.width,c.height)}
function connect(){if(ws)ws.close();ws=new WebSocket(`${location.protocol==="https:"?"wss":"ws"}://${location.host}/ws/live`);ws.onmessage=e=>render(JSON.parse(e.data));ws.onclose=()=>setTimeout(connect,1500)}
async function mutate(url,body){const r=await fetch(url,{method:"POST",headers:{"content-type":"application/json","X-WiEvac-CSRF":csrf},credentials:"same-origin",body:body===undefined?undefined:JSON.stringify(body)});const text=await r.text();if(!r.ok)throw new Error(text);return text?JSON.parse(text):{}}
$("login").onsubmit=async e=>{e.preventDefault();const r=await fetch("/api/v1/auth/login",{method:"POST",headers:{"content-type":"application/json"},credentials:"same-origin",body:JSON.stringify({username:$("username").value,password:$("password").value})});const data=await r.json();csrf=data.csrf||"";$("login-status").textContent=r.ok?"Đã đăng nhập":"Sai thông tin";if(r.ok)connect()};
$("mode-form").onsubmit=async e=>{e.preventDefault();try{await mutate("/api/v1/mode",{mode:$("mode-value").value,reason:$("mode-reason").value,lease_seconds:Number($("mode-lease").value)});toast("Đã áp dụng mode lease")}catch(x){toast(x.message)}};
$("control").onsubmit=async e=>{e.preventDefault();try{await mutate(`/api/v1/nodes/${encodeURIComponent($("target").value)}/action`,{command:$("command").value,value:$("command-value").value===""?null:Number($("command-value").value),reason:$("reason").value,confirm:$("confirm").checked});toast("Đã tạo command")}catch(x){toast(x.message)}};
$("grant-form").onsubmit=async e=>{e.preventDefault();try{await mutate(`/api/v1/nodes/${encodeURIComponent($("grant-target").value)}/grant`,{max_packets:Number($("grant-packets").value),max_bytes:Number($("grant-bytes").value),duration_ms:Number($("grant-duration").value),max_rate_x100:Number($("grant-rate").value),replace:$("grant-replace").checked,reason:$("grant-reason").value});toast("Đã tạo GRANT_V2")}catch(x){toast(x.message)}};
$("discovery").onsubmit=async e=>{e.preventDefault();try{await mutate(`/api/v1/zones/${Number($("discovery-zone").value)}/discovery`);toast("Đã phát một discovery epoch")}catch(x){toast(x.message)}};
$("experiment-form").onsubmit=async e=>{e.preventDefault();try{await mutate("/api/v1/experiments",{nodes:[...$("experiment-nodes").selectedOptions].map(x=>x.value),scenario:Number($("experiment-scenario").value),duration_s:Number($("experiment-duration").value),expected_rate_hz:Number($("experiment-rate").value),body_size:$("experiment-body").value,loss_percent:Number($("experiment-loss").value)});toast("Experiment đã bắt đầu")}catch(x){toast(x.message)}};
$("experiments").onclick=async e=>{if(e.target.dataset.stop)try{await mutate(`/api/v1/experiments/${encodeURIComponent(e.target.dataset.stop)}/stop`);toast("Đang dừng experiment")}catch(x){toast(x.message)}if(e.target.dataset.recover)try{await mutate(`/api/v1/experiments/${encodeURIComponent(e.target.dataset.recover)}/recover`);toast("Đã chạy lại cleanup")}catch(x){toast(x.message)}if(e.target.dataset.export)try{const r=await fetch(`/api/v1/experiments/${encodeURIComponent(e.target.dataset.export)}/export`,{credentials:"same-origin",headers:{"X-WiEvac-CSRF":csrf}});if(!r.ok)throw new Error(await r.text());const blob=new Blob([JSON.stringify(await r.json(),null,2)],{type:"application/json"}),a=document.createElement("a");a.href=URL.createObjectURL(blob);a.download=`wievac-experiment-${e.target.dataset.export}.json`;a.click();URL.revokeObjectURL(a.href)}catch(x){toast(x.message)}};
show("overview");
