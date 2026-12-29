'use client';
import {useEffect,useState} from 'react';

const prefix = 'hydrocare.greenhouse.v1.';
const standard = ['Peram','Semai','Tanam','Estimasi polinasi','Estimasi tes Brix','Estimasi panen','Populasi','Umur (HST)','Tanggal'];
function greenhouse(name,columns=[]) {
  return {name, columns, rows:standard.map((label,i)=>({label,field:label,type:[6,7].includes(i)?'number':'date'}))};
}
const captions = ['Peram','Semai','Tanam','Est polinasi','Est test Brix','Est panen','Populasi','Umur','Tanggal'];

function referenceBoard() {
  const board = greenhouse('GH 01');
  const varieties = [
    ['Inthanon','30-7-26','31-7-26','12 Agustus 2026','2-9-26 / 21 HST','7-10-26 / 56 HST','17-10-26 / 66 HST','430','55 HST','6'],
    ['Honey globe','30-7-26','31-7-26','12-8-26','2-10-26','7-10-26','17-10-26','350','','Okt'],
    ['the blus','30-7-26','31-7-26','12-8-26','2-10-26','7-10-26','17-10-26','70','','2026']
  ];
  return {...board, heading:'GH : 01', stamp:'11-10-26 = 60 HST', population:'850', foot:'Hari tgl : 2',
    columns:varieties.map(([name,...values],i)=>({
      name,...Object.fromEntries(standard.map((field,j)=>[field,values[j]])),
      foot:['30 HST','','campur 18 = 15 HST'][i]
    }))};
}
function uid() {return Date.now().toString(36)+'-'+Math.random().toString(36).slice(2);}
export default function Board(){
  const [houses,setHouses]=useState({});
  const [selected,select]=useState('');
  const [message,setMessage]=useState('');
  const [tool,setTool]=useState('');
  const [item,setItem]=useState('');
  const [ready,setReady]=useState(false);
  useEffect(()=>{
    try {
      const loaded = {};
      for(const key of Object.keys(localStorage).filter(k=>k.startsWith(prefix))) {
        const saved=JSON.parse(localStorage.getItem(key));
        if(saved) loaded[key.slice(prefix.length)] = saved;
      }
      const legacy = JSON.parse(localStorage.getItem('hydrocare.papan.v1'));
      if (localStorage.getItem(prefix+'main')===null && legacy?.length) loaded.main=greenhouse('Greenhouse 1',legacy);
      if (localStorage.getItem(prefix+'reference')===null) loaded.reference=referenceBoard();
      setHouses(loaded);
      const last=localStorage.getItem('hydrocare.selected');
      select(loaded[last]?last:loaded.reference?'reference':Object.keys(loaded)[0]??'');
      setReady(true);
    } catch {setMessage('Papan gagal dibaca dari browser.');}
  },[]);
  const board=houses[selected];
  function persist(id,next) {
    try {
      localStorage.setItem(prefix+id,JSON.stringify(next));
      setHouses(previous=>({...previous,[id]:next}));
      setMessage('Papan tersimpan di browser ini.');
      return true;
    } catch {setMessage('Penyimpanan browser penuh atau tidak tersedia.');return false;}
  }
  function choose(id) {
    setTool('');
    select(id);
    try {localStorage.setItem('hydrocare.selected',id);} catch {}
  }
  function add(event,kind){
    event.preventDefault();
    const form=event.currentTarget;
    const name=form.elements.label.value.trim();
    if(!name) return setMessage('Isi nama terlebih dahulu.');
    const used=kind==='house'?Object.values(houses).map(h=>h.name):kind==='row'?board.rows.map(r=>r.label):board.columns.map(c=>c.name);
    if(used.some(s=>s.toLowerCase()===name.toLowerCase())) return setMessage('Nama tersebut sudah digunakan.');
    let ok;
    if(kind==='house'){
      const id=uid();
      ok=persist(id,greenhouse(name));
      if(ok) choose(id);
    } else if(kind==='row'){
      ok=persist(selected,{...board,rows:[...board.rows,{label:name,type:form.elements.type.value,field:uid()}]});
    } else {
      ok=persist(selected,{...board,columns:[...board.columns,{name}]});
    }
    if(ok) {
      setTool('');
      setMessage(kind==='house'?'Profil GH dan papan '+name+' dibuat.':name+' ditambahkan ke '+board.name+'.');
    }
  }
  const labels={house:'greenhouse',column:'varietas',row:'kegiatan'};
  function choices(kind){
    if(kind==='house') return Object.entries(houses).map(([id,h])=>[id,h.name]);
    if(kind==='column') return (board?.columns??[]).map((c,i)=>[String(i),c.name]);
    return (board?.rows??[]).map(r=>[r.field,r.label]);
  }
  const options=tool?choices(tool):[];
  function nameInput(kind,id,display){
    const label='Ubah nama '+labels[kind]+' '+display;
    function finish(input){
      const nextName=input.value.trim();
      input.value=display;
      if(nextName===display) return;
      if(!nextName || choices(kind).some(([key,value])=>key!==id && value.toLowerCase()===nextName.toLowerCase())){
        setMessage(nextName?'Nama tersebut sudah digunakan.':'Nama wajib diisi.');
        return;
      }
      let next;
      if(kind==='house') next={...board,name:nextName,heading:nextName};
      else if(kind==='column') next={...board,columns:board.columns.map((c,i)=>String(i)===id?{...c,name:nextName}:c)};
      else next={...board,rows:board.rows.map(r=>r.field===id?{...r,label:nextName}:r)};
      if(persist(selected,next)) setMessage('Nama '+labels[kind]+' disimpan.');
    }
    return <input key={JSON.stringify([selected,id,display])} className="editable-name" aria-label={label} title={label}
      defaultValue={display} maxLength={70} onFocus={e=>e.target.select()} onBlur={e=>finish(e.currentTarget)}
      onKeyDown={e=>{
        if(e.nativeEvent.isComposing) return;
        if(e.key==='Escape') e.currentTarget.value=display;
        if(e.key==='Escape' || e.key==='Enter'){e.preventDefault();e.currentTarget.blur();}
      }}/>;
  }
  function removeItem(){
    const label=options.find(([id])=>id===item)?.[1];
    if(!label) return;
    const impact={house:'Seluruh isi papan greenhouse ini ikut terhapus.',column:'Seluruh isian varietas ini ikut terhapus.',row:'Isian kegiatan ini pada semua varietas di papan ini ikut terhapus.'};
    if(!window.confirm('Hapus '+label+'? '+impact[tool])) return;
    if(tool==='house'){
      try {localStorage.setItem(prefix+item,'null');}
      catch {return setMessage('Penghapusan gagal disimpan.');}
      const remaining={...houses};
      delete remaining[item];
      setHouses(remaining);
      if(item===selected) choose(Object.keys(remaining)[0]??'');
    } else {
      const next=tool==='column'?{...board,columns:board.columns.filter((_,i)=>String(i)!==item)}:
        {...board,rows:board.rows.filter(r=>r.field!==item),columns:board.columns.map(c=>{
          const copy={...c};delete copy[item];return copy;
        })};
      if(!persist(selected,next)) return;
    }
    setTool('');setMessage(label+' dihapus.');
  }
  function cell(index,field,value){
    persist(selected,{...board,columns:board.columns.map((col,i)=>i===index?{...col,[field]:value}:col)});
  }
  function note(label,field,prefix=''){
    return <label>{prefix}<input aria-label={label} value={board[field]??(field==='heading'?board.name:'')} onChange={e=>persist(selected,{...board,[field]:e.target.value})}/></label>;
  }
  return <>{ready && <><div className="board-picker">
    {board && <label>Greenhouse aktif <select value={selected} onChange={e=>choose(e.target.value)}>{Object.entries(houses).map(([id,h])=><option key={id} value={id}>{h.name}</option>)}</select></label>}
    {Object.entries(labels).filter(([kind])=>board || kind==='house').map(([kind,label])=><button key={kind} aria-expanded={tool===kind} onClick={()=>{setTool(tool===kind?'':kind);setItem('');setMessage('');}}>{kind==='house'?'Kelola greenhouse':'Kelola '+label}</button>)}
    </div>
    {tool && <div className="board-manager"><form key={tool} onSubmit={e=>add(e,tool)}>
      <label>Nama {labels[tool]} baru<input required maxLength={70} name="label" placeholder={tool==='column'?'Misalnya Inthanon atau Honey Globe':undefined}/></label>
      {tool==='row' && <label>Jenis isian<select name="type"><option value="date">Tanggal</option><option value="number">Angka</option><option value="text">Teks</option></select></label>}
      <button>{tool==='house'?'Buat profil GH dan papan':'Tambah '+labels[tool]}</button></form>
      {options.length>0 && <form onSubmit={e=>{e.preventDefault();removeItem();}}><label>Hapus {labels[tool]}<select value={item} onChange={e=>setItem(e.target.value)}>
        <option value="">Pilih {labels[tool]}</option>{options.map(([id,label])=><option key={id} value={id}>{label}</option>)}</select></label>
        <button disabled={!item} className="delete-item">Hapus {labels[tool]}</button></form>}
    </div>}</>}
    <p role="status">{message}</p>
    {ready && !board && <p>Buat profil greenhouse untuk memulai papan kegiatan.</p>}
    {board && <>
    <p className="rename-hint">Klik nama pada papan untuk mengubahnya.</p>
    <div className="farm-frame"><div className="farm-scroll" tabIndex={0} role="region" aria-label="Papan kegiatan greenhouse"><table className="farm-board" style={{minWidth:380+board.columns.length*175}}>
    <caption><div className="farm-heading">{note('Tanggal dan umur papan','stamp','TGL : ')}<label>{nameInput('house',selected,board.heading||board.name)}</label>{note('Populasi papan','population','P : ')}</div></caption>
    <thead><tr><th scope="col">NO</th><th scope="col">KEGIATAN</th>{board.columns.map((col,i)=><th key={i} scope="col">{nameInput('column',String(i),col.name)}</th>)}</tr></thead>
    <tbody>{board.rows.map((row,j)=>{
      const index=standard.indexOf(row.field);
      const type=selected==='reference' && index>=0?'text':row.type;
      return <tr key={row.field}><td>{j+1}.</td><th scope="row">{nameInput('row',row.field,row.field===row.label?(captions[index]??row.label):row.label)}</th>{board.columns.map((col,i)=><td key={i}><input aria-label={row.label+' · '+col.name} type={type} step={type==='number'?'any':undefined} value={col[row.field]??''} onChange={e=>cell(i,row.field,e.target.value)}/></td>)}</tr>;
    })}</tbody>
    <tfoot><tr><td></td><td>{note('Catatan hari dan tanggal','foot')}</td>{board.columns.map((col,i)=><td key={i}><input aria-label={'Catatan · '+col.name} value={col.foot??''} onChange={e=>cell(i,'foot',e.target.value)}/></td>)}</tr></tfoot>
    </table></div></div>
    {!board.columns.length && <p>Tambahkan varietas untuk mulai mengisi tabel.</p>}
    </>}</>;
}
