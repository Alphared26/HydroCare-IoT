'use client';
import { useEffect, useRef, useState } from 'react';
import { Records } from './Records';
import { Chart, LineController, LinearScale, LineElement, PointElement, Tooltip } from 'chart.js';

Chart.register(LineController, LinearScale, LineElement, PointElement, Tooltip);
const metrics = [
  ['temp','Suhu air','°C',-55,125],
  ['tandon','Sensor tandon','ADC',0,4095],
  ['media','Sensor media','ADC',0,4095],
  ['rssi','Sinyal WiFi','dBm',-120,0]
];
const relayNames = ['Pompa 1 (Tandon -> Media)','Pompa 2 (Buang Air Panas)'];
const alarms = {
  DRY_RUN:'Tandon kosong!',
  NO_FLOW:'Media mampet!',
  MEDIA_DRY:'Media kering!',
  TEMP_HIGH:'Air panas! Pompa 2 aktif',
  TEMP_ERR:'Sensor suhu DS18B20 tidak terbaca'
};
const alarmSounds = ['Beep','Cepat','Sirene','Dobel'];
const startSounds = ['Naik','Turun','Ceria','Senyap'];
const idleModes = ['Lampu Mati + Jam & Tanggal','Lampu Nyala + Jam & Tanggal','Lampu Mati + Ringkas'];
const defaultCfg = {suhu:28,dPan:7,dDin:5,mKer:500,mPen:2500,tKos:700,dKer:20,dMam:30,p1On:0,p1Off:5,p2Max:5,alm:0,str:0,iDtk:60,iMod:0,mDtk:60};
const clock = new Intl.DateTimeFormat('id-ID',{timeStyle:'medium',timeZone:'Asia/Jakarta'});
const numbers = new Intl.NumberFormat('id-ID');
const missing = 'Data IoT belum ada';
const modes = ['AUTO','ON','OFF'];
const sharedDevice = 'hydrocare_klp4';

function rssiLabel(rssi) {
  if (rssi == null) return '';
  if (rssi >= -60) return 'Sangat bagus';
  if (rssi >= -75) return 'Cukup';
  return 'Lemah';
}

function Metric({label, value, unit, hint}) {
  return <div className="metric"><dt>{label}</dt><dd>{value == null ? <small>{missing}</small> : numbers.format(value)} <small>{value != null && unit}</small>{hint && <><br/><small className="muted">{hint}</small></>}</dd></div>;
}

function Trend({samples, metric}) {
  const canvas = useRef(null);
  const chart = useRef(null);
  useEffect(() => {
    chart.current = new Chart(canvas.current, {type:'line',data:{datasets:[{
      data:[],borderColor:'#23684f',borderWidth:2,pointRadius:1,pointHitRadius:8
    }]},options:{responsive:true,maintainAspectRatio:false,animation:false,parsing:false,
      scales:{x:{type:'linear',ticks:{maxTicksLimit:5,callback:v=>clock.format(v)}}, y:{type:'linear'}},
      plugins:{tooltip:{callbacks:{title:items=>clock.format(items[0].parsed.x)+' WIB'}}}
    }});
    return () => chart.current.destroy();
  },[]);
  useEffect(() => {
    const dataset = chart.current.data.datasets[0];
    dataset.label = metric[1] + ' ' + metric[2];
    dataset.data = samples.map(s => ({x:s.at,y:s[metric[0]]}));
    const first = samples[0]?.at;
    const last = samples.at(-1)?.at;
    Object.assign(chart.current.options.scales.x,{min:first,max:first === last && first ? last + 1000 : last});
    chart.current.update('none');
  },[samples,metric]);
  return <div className="plot" hidden={!samples.length}><canvas ref={canvas} role="img" aria-describedby="trend-summary" aria-label={'Tren '+metric[1]+' selama sesi monitoring'} /></div>;
}

export default function Monitor() {
  const [device,setDevice] = useState(null);
  useEffect(()=>{
    const requested = new URLSearchParams(location.search).get('device');
    setDevice(requested ?? sharedDevice);
  },[]);
  const topic = 'hydrocare/'+device+'/telemetry';
  const heading = useRef(null);
  const previousPage = useRef(null);
  const [page,setPage] = useState('monitoring');
  const pages = {monitoring:'Monitoring',kontrol:'Kontrol',logbook:'Logbook',pengaturan:'Pengaturan'};
  const title = page==='monitoring'?'Monitoring tandon':pages[page];
  useEffect(()=>{
    document.title=title+' · HydroCare-IoT';
    if(previousPage.current && previousPage.current!==page) heading.current?.focus({preventScroll:true});
    previousPage.current=page;
  },[page,title]);
  function pathFor(id) { return '/monitor/' + (id === 'monitoring' ? '' : id + '/') + (typeof window==='undefined'?'':location.search); }
  useEffect(()=>{
    function sync() {
      const id = location.hash.slice(1) || location.pathname.split('/')[2];
      const next = ['kontrol','logbook','pengaturan'].includes(id) ? id : 'monitoring';
      setPage(next);
      if(location.hash) history.replaceState(null,'',pathFor(next));
    }
    sync(); window.addEventListener('popstate',sync);
    return ()=>window.removeEventListener('popstate',sync);
  },[]);
  const mqttClient = useRef(null);
  const pending = useRef(null);
  const pendingCfg = useRef(null);
  const [commandStatus,setCommandStatus] = useState('');
  const [cfgStatus,setCfgStatus] = useState('');
  const [samples,setSamples] = useState([]);
  const [status,setStatus] = useState('Menghubungkan ke broker…');
  const [now,setNow] = useState(0);
  const [selected,select] = useState('temp');
  useEffect(() => {
    if (!device) return;
    if (!/^[a-zA-Z0-9_-]{1,36}$/.test(device)) {setStatus('ID perangkat tidak valid');return;}
    let closed = false, client;
    let lastDirect = 0;
    function receive(s,at) {
        if(s?.device !== device) return;
        const sample = {at, payload:s, alarm:typeof s.alarm==='string'?s.alarm:null,
          relay:Array.isArray(s.relay)?s.relay:[], override:Array.isArray(s.override)?s.override:[],
          cfg:s.cfg && typeof s.cfg==='object'?s.cfg:null};
        for(const [key,,,min,max] of metrics) {
          sample[key] = Number.isFinite(s[key]) && s[key]>=min && s[key]<=max ? s[key] : null;
        }
        const cmd = pending.current;
        if(cmd && at >= cmd.sent && sample.override[cmd.index]===cmd.mode) {
          pending.current=null; setCommandStatus('ESP32 mengonfirmasi mode '+modes[cmd.mode]+' untuk '+relayNames[cmd.index]+'.');
        }
        const cfgWait = pendingCfg.current;
        if(cfgWait && at >= cfgWait.sent && sample.cfg) {
          pendingCfg.current=null; setCfgStatus('Pengaturan tersimpan di NVS ESP32.');
        }
        setSamples(previous=>previous.at(-1)?.at >= at ? previous : [...previous.filter(item=>item.at>=sample.at-86400000).slice(-8640),sample]);
        setStatus('Telemetri diterima');
    }
    async function readSnapshot() {
      if (device!==sharedDevice || Date.now()-lastDirect<15000) return;
      try {
        const response = await fetch('/monitor/telemetry',{cache:'no-store'});
        const {latest} = await response.json();
        if (!closed && latest && Date.now()-lastDirect>=15000) receive(latest.data, latest.at);
      } catch { /* The browser MQTT subscription remains available. */ }
    }
    readSnapshot();
    const poll = setInterval(readSnapshot,5000);
    const timer = setInterval(()=>{
      setNow(Date.now());
      if (pending.current && Date.now()-pending.current.sent>30000) {
        pending.current=null; setCommandStatus('ESP32 belum mengonfirmasi perintah.');
      }
      if (pendingCfg.current && Date.now()-pendingCfg.current.sent>30000) {
        pendingCfg.current=null; setCfgStatus('ESP32 belum mengonfirmasi pengaturan.');
      }
    },1000);
    import('mqtt').then(({connect})=>{
      if (closed) return;
      client = connect('wss://broker.hivemq.com:8884/mqtt',{reconnectPeriod:3000});
      mqttClient.current = client;
      client.on('connect',()=>client.subscribe(topic,(error,grants)=>{
        setStatus(error || !grants?.length || grants[0].qos === 128 ? 'Langganan MQTT gagal' : 'Dashboard terhubung ke broker');
      }));
      client.on('offline',()=>setStatus('Broker terputus · Mencoba lagi'));
      client.on('error',()=>setStatus('Koneksi broker bermasalah'));
      client.on('message',(channel,raw,packet)=>{
        if(channel !== topic || packet.retain) return;
        let s;
        try { s = JSON.parse(raw.toString()); } catch { return; }
        if(s?.device !== device) return;
        lastDirect = Date.now();
        receive(s,lastDirect);
      });
    }).catch(()=>setStatus('Koneksi MQTT gagal dimuat'));
    return ()=>{ closed=true; clearInterval(poll); clearInterval(timer); client?.end(true); };
  },[device,topic]);
  const latest = samples.at(-1);
  const current = latest && now-latest.at<=30000 ? latest : null;
  const espCfg = latest?.cfg ? {...defaultCfg, ...latest.cfg} : defaultCfg;
  const metric = metrics.find(item=>item[0]===selected);
  const firstReading = samples.find(s=>s[metric[0]]!=null);
  const lastReading = samples.findLast(s=>s[metric[0]]!=null);
  function reading(sample) {
    return numbers.format(sample[metric[0]])+' '+metric[2]+' ('+clock.format(sample.at)+' WIB)';
  }
  function sendCommand(index,mode) {
    const client = mqttClient.current;
    if (!client?.connected || !latest || Date.now()-latest.at>30000 || pending.current) return;
    const command = {index,mode,sent:Date.now()};
    pending.current = command;
    setCommandStatus('Menunggu konfirmasi ESP32 untuk '+relayNames[index]+'.');
    client.publish('hydrocare/'+device+'/cmd','R'+(index+1)+':'+modes[mode],{qos:0,retain:false},error=>{
      if(error && pending.current===command) {
        pending.current=null; setCommandStatus('Pengiriman perintah gagal.');
      }
    });
  }
  function sendRawCmd(payload, msgText) {
    const client = mqttClient.current;
    if (!client?.connected || !current) return;
    client.publish('hydrocare/'+device+'/cmd',payload,{qos:0,retain:false},error=>{
      setCfgStatus(error ? 'Gagal mengirim perintah.' : msgText);
    });
  }
  function saveSettings(event) {
    event.preventDefault();
    const client = mqttClient.current;
    if (!client?.connected || !current) return;
    const f = event.currentTarget.elements;
    const payload = [
      'suhu='+f.suhu.value, 'dPan='+f.dPan.value, 'dDin='+f.dDin.value,
      'mKer='+f.mKer.value, 'mPen='+f.mPen.value, 'tKos='+f.tKos.value,
      'dKer='+f.dKer.value, 'dMam='+f.dMam.value,
      'p1On='+f.p1On.value, 'p1Off='+f.p1Off.value, 'p2Max='+f.p2Max.value,
      'alm='+f.alm.value, 'str='+f.str.value,
      'iDtk='+f.iDtk.value, 'iMod='+f.iMod.value, 'mDtk='+f.mDtk.value
    ].join(',');
    pendingCfg.current = {sent:Date.now()};
    setCfgStatus('Mengirim pengaturan ke ESP32…');
    client.publish('hydrocare/'+device+'/cmd','CFG:'+payload,{qos:0,retain:false},error=>{
      if(error) { pendingCfg.current=null; setCfgStatus('Pengiriman pengaturan gagal.'); }
    });
  }
  function metricHint(key) {
    if (!current || current[key] == null) return '';
    if (key === 'temp') return current.temp > espCfg.suhu ? 'Melebihi batas ('+espCfg.suhu+'°C)' : 'Normal (batas '+espCfg.suhu+'°C)';
    if (key === 'tandon') return current.tandon < espCfg.tKos ? 'Kosong (<'+espCfg.tKos+')' : 'Aman (min '+espCfg.tKos+')';
    if (key === 'media') return current.media > espCfg.mPen ? 'Penuh / Mampet (>' + espCfg.mPen + ')' : current.media < espCfg.mKer ? 'Kering (<' + espCfg.mKer + ')' : 'Normal ('+espCfg.mKer+'–'+espCfg.mPen+')';
    if (key === 'rssi') return rssiLabel(current.rssi);
    return '';
  }
  return <>
    <a className="skip" href="#page-title" onClick={e=>{e.preventDefault();heading.current?.focus();}}>Ke isi halaman</a><header><div className="wrap bar"><strong className="wordmark">HydroCare-IoT</strong><nav aria-label="Menu utama">{Object.entries(pages).map(([id,label])=><a key={id} href={pathFor(id)} aria-current={page===id?'page':undefined} onClick={event=>{
      if(event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
      event.preventDefault(); history.pushState(null,'',pathFor(id)); setPage(id); window.scrollTo(0,0);
    }}>{label}</a>)}</nav></div></header>
    <main className="wrap" id="monitoring">
      <p className="farm-name">Harmoni Jaya Farm · Melon Hidroponik{['monitoring','kontrol','pengaturan'].includes(page) && <> · ESP32 {device && <code>{device}</code>}</>}</p><h1 tabIndex={-1} ref={heading} id="page-title">{title}</h1>
      <div hidden={!['monitoring','kontrol','pengaturan'].includes(page)}><p role="status">{status} · {latest ? 'Terakhir diterima '+clock.format(latest.at)+' WIB' : 'Menunggu kiriman ESP32'}{latest && now-latest.at>30000 && ' · Data belum diperbarui'}</p>
      {current?.alarm && current.alarm!=='OK' && <aside><strong>{alarms[latest.alarm] || 'Alarm perangkat'}</strong></aside>}
      </div>{page==='monitoring' && <>
      {current && <p className="muted">
        Pompa 1: <strong>{current.relay?.[0]?'Aktif':'Mati'}</strong> ({modes[current.override?.[0]]||'AUTO'}) ·
        Pompa 2: <strong>{current.relay?.[1]?'Aktif':'Mati'}</strong> ({modes[current.override?.[1]]||'AUTO'}) ·
        Batas suhu: <strong>{espCfg.suhu}°C</strong>
      </p>}
      <dl className="metrics">{metrics.map(([key,label,unit])=><Metric key={key} label={label} unit={unit} value={current?.[key]} hint={metricHint(key)}/>)}</dl>
      {latest && <details><summary>Bandingkan dengan Serial Monitor ESP32</summary>
      <p>Topik MQTT <code>{topic}</code> · Diterima {clock.format(latest.at)} WIB</p>
      <pre style={{whiteSpace:'pre-wrap',overflowWrap:'anywhere'}}>{JSON.stringify(latest.payload,null,2)}</pre></details>}
      <section><div className="bar"><h2>Tren sesi ini</h2><label>Parameter <select value={selected} onChange={e=>select(e.target.value)}>{metrics.map(([key,label])=><option key={key} value={key}>{label}</option>)}</select></label></div>
      <Trend samples={samples} metric={metric}/>
      <p id="trend-summary" className="muted">{firstReading ? metric[1]+' awal '+reading(firstReading)+' · Terakhir '+reading(lastReading) : missing}</p></section>
      </>}{page==='kontrol' && <section id="kontrol"><h2>Aktuator tandon</h2>{!current && <p className="muted">Kontrol tersedia setelah telemetri terbaru diterima.</p>}<ul>{relayNames.map((name,i)=>{
        const state = current?.relay?.[i];
        const mode = current?.override?.[i];
        const ready = mqttClient.current?.connected && [0,1].includes(state) && modes[mode] && now-latest.at<=30000;
        return <li key={name}><span>{name}</span><strong>{state===1?'Aktif':state===0?'Nonaktif':missing}</strong>
          <div className="actions">{['Otomatis','Aktifkan','Nonaktifkan'].map((label,index)=>
            <button type="button" key={label} aria-label={label+' '+name} aria-pressed={mode===index}
              disabled={!ready || !!pending.current || mode===index} onClick={()=>sendCommand(i,index)}>{label}</button>)}</div></li>;
      })}</ul>
      {current?.alarm && current.alarm!=='OK' && <p><button type="button" onClick={()=>{mqttClient.current?.publish('hydrocare/'+device+'/cmd','CMD:MUTE');setCommandStatus('Perintah mute buzzer dikirim.');}}>Matikan Bunyi Buzzer (Mute)</button></p>}
      <p role="status">{commandStatus}</p></section>}
      <Records page={page}/>
      {page==='pengaturan' && <section id="pengaturan"><h2>Pengaturan ESP32 (NVS)</h2>
      <p className="muted">{current ? 'Nilai saat ini dibaca langsung dari ESP32. Perubahan disimpan ke memori NVS ESP32.' : 'Menunggu ESP32 online untuk mengubah pengaturan.'}</p>
      <form key={JSON.stringify(espCfg)} onSubmit={saveSettings}>
        <label>Batas suhu air panas (20–45 °C)<input name="suhu" type="number" step="0.5" min="20" max="45" required defaultValue={espCfg.suhu}/></label>
        <label>Tunda panas sebelum Pompa 2 ON (0–60 dtk)<input name="dPan" type="number" min="0" max="60" required defaultValue={espCfg.dPan}/></label>
        <label>Tunda dingin sebelum Pompa 2 OFF (0–60 dtk)<input name="dDin" type="number" min="0" max="60" required defaultValue={espCfg.dDin}/></label>
        <label>Ambang sensor media kering (0–4050)<input name="mKer" type="number" step="50" min="0" max="4050" required defaultValue={espCfg.mKer}/></label>
        <label>Ambang sensor media penuh/mampet (0–4050)<input name="mPen" type="number" step="50" min="0" max="4050" required defaultValue={espCfg.mPen}/></label>
        <label>Ambang sensor tandon kosong (0–4050)<input name="tKos" type="number" step="50" min="0" max="4050" required defaultValue={espCfg.tKos}/></label>
        <label>Tunda alarm media kering (5–120 dtk)<input name="dKer" type="number" step="5" min="5" max="120" required defaultValue={espCfg.dKer}/></label>
        <label>Tunda alarm media mampet (5–120 dtk)<input name="dMam" type="number" step="5" min="5" max="120" required defaultValue={espCfg.dMam}/></label>
        <label>Pompa 1 interval nyala (0=terus, 1–60 mnt)<input name="p1On" type="number" min="0" max="60" required defaultValue={espCfg.p1On}/></label>
        <label>Pompa 1 jeda mati (1–60 mnt)<input name="p1Off" type="number" min="1" max="60" required defaultValue={espCfg.p1Off}/></label>
        <label>Pompa 2 batas max nyala (0=bebas, 1–30 mnt)<input name="p2Max" type="number" min="0" max="30" required defaultValue={espCfg.p2Max}/></label>
        <label>Nada alarm<select name="alm" defaultValue={espCfg.alm}>{alarmSounds.map((n,i)=><option key={n} value={i}>{n}</option>)}</select></label>
        <label>Nada startup<select name="str" defaultValue={espCfg.str}>{startSounds.map((n,i)=><option key={n} value={i}>{n}</option>)}</select></label>
        <label>Waktu idle LCD (0=OFF, 15–300 dtk)<input name="iDtk" type="number" step="15" min="0" max="300" required defaultValue={espCfg.iDtk}/></label>
        <label>Mode layar idle<select name="iMod" defaultValue={espCfg.iMod}>{idleModes.map((n,i)=><option key={n} value={i}>{n}</option>)}</select></label>
        <label>Durasi silent buzzer (15–600 dtk)<input name="mDtk" type="number" step="15" min="15" max="600" required defaultValue={espCfg.mDtk}/></label>
        <div className="actions">
          <button type="submit" disabled={!current || !mqttClient.current?.connected}>Simpan ke ESP32</button>
          <button type="button" disabled={!current || !mqttClient.current?.connected} onClick={()=>{if(window.confirm('Reset semua pengaturan ESP32 ke default?')){pendingCfg.current={sent:Date.now()};sendRawCmd('CMD:RESET','Mengirim perintah reset ke ESP32…');}}}>Reset Default ESP32</button>
        </div>
      </form>
      <p role="status">{cfgStatus}</p>
      </section>}
    </main></>;
}
