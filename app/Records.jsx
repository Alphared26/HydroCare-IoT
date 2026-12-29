'use client';
import Board from './Board';
import {useEffect, useState} from 'react';

const prefix = 'hydrocare.spray.v1.';

export function Records({page}) {
  const [entries, setEntries] = useState([]);
  const [logMessage, setLogMessage] = useState('');
  function readLogs() {
    try {
      const rows = Object.keys(localStorage).filter(k=>k.startsWith(prefix))
        .map(k=>({...JSON.parse(localStorage.getItem(k)), id:k}))
        .filter(row=>typeof row.date==='string' && typeof row.material==='string')
        .sort((a,b)=>b.date.localeCompare(a.date) || b.created-a.created);
      setEntries(rows);
    } catch { setLogMessage('Riwayat browser gagal dibaca.'); }
  }
  useEffect(()=>{
    function sync(event) {
      if (!event.key || event.key.startsWith(prefix)) readLogs();
    }
    readLogs();
    window.addEventListener('storage',sync);
    return ()=>window.removeEventListener('storage',sync);
  },[]);
  function saveEntry(event) {
    event.preventDefault();
    const form = event.currentTarget;
    const {date,material,notes} = form.elements;
    if (!material.value.trim()) { setLogMessage('Isi nama bahan penyemprotan.'); return; }
    const created = Date.now();
    try {
      localStorage.setItem(prefix+created+'-'+Math.random().toString(36).slice(2),JSON.stringify({created,date:date.value,material:material.value.trim(),notes:notes.value.trim()}));
      form.reset(); readLogs(); setLogMessage('Catatan tersimpan.');
    } catch { setLogMessage('Catatan gagal disimpan di browser.'); }
  }
  return <section hidden={page!=='logbook'} id="logbook"><Board/><details><summary>Catatan penyemprotan</summary><h2>Logbook penyemprotan</h2><p className="muted">Catatan tersimpan di browser ini.</p>
    <form onSubmit={saveEntry}><label>Tanggal penyemprotan<input type="date" name="date" required/></label>
    <label>Bahan penyemprotan<input name="material" maxLength={100} required/></label>
    <label>Catatan<textarea name="notes" maxLength={400}/></label><button>Simpan catatan</button></form>
    <p role="status">{logMessage}</p><h3>Riwayat penyemprotan</h3>{entries.length===0 && <p>Belum ada catatan.</p>}
    <ul>{entries.map(row=><li key={row.id}><time>{row.date}</time><strong>{row.material}</strong><span>{row.notes}</span></li>)}</ul></details></section>;
}
