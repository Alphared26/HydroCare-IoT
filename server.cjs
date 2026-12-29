const http = require('node:http');
const path = require('node:path');
const fs = require('node:fs/promises');

// Keep receiving telemetry even when no operator has a dashboard open.
const device = 'hydrocare_klp4';
const topic = 'hydrocare/' + device + '/telemetry';
const broker = require('mqtt').connect('wss://broker.hivemq.com:8884/mqtt', {reconnectPeriod:3000});
let latest = null;
broker.on('connect', () => broker.subscribe(topic));
broker.on('error', () => {});
broker.on('message', (channel, bytes, packet) => {
  if (channel !== topic || packet.retain || bytes.length > 4096) return;
  let data;
  try { data = JSON.parse(bytes.toString()); } catch { return; }
  if (data?.device === device) latest = {data, at:Date.now()};
});
http.createServer(async (req, res) => {
  const url = new URL('http://localhost' + req.url);
  if (url.pathname === '/' || url.pathname === '/wireframe.html') {
    return res.writeHead(302, {Location:'/monitor/'}).end();
  }
  if (url.pathname === '/monitor/telemetry') {
    return res.writeHead(200, {'Content-Type':'application/json','Cache-Control':'no-store'}).end(JSON.stringify({latest}));
  }
  if (url.pathname === '/monitor/sketch.ino') {
    res.setHeader('Content-Disposition','attachment; filename="esp32_hydroponik_v10.ino"');
    const sketch = await fs.readFile(path.join(__dirname,'esp32_hydroponik_v10/esp32_hydroponik_v10.ino'),'utf8');
    return res.end(sketch);
  }
  let route;
  if (/^\/monitor(?:\/(?:kontrol|logbook|pengaturan))?\/?$/.test(url.pathname)) {
    route = ['out/index.html', 'text/html'];
  } else if (/^\/monitor\/_next\/static\/(?:[a-zA-Z0-9_-]+\/)*[a-zA-Z0-9_.-]+\.(js|css)$/.test(url.pathname)) {
    route = ['out' + url.pathname.slice('/monitor'.length),
      url.pathname.endsWith('.js') ? 'text/javascript' : 'text/css'];
  }
  if (url.pathname === '/monitor/fonts/Kalam.ttf') route = ['app/fonts/Kalam.ttf', 'font/ttf'];
  if (!route) return res.writeHead(404).end();
  try {
    const data = await fs.readFile(path.join(__dirname, route[0]));
    res.writeHead(200, {'Content-Type': route[1] + '; charset=utf-8'}).end(data);
  } catch {
    res.writeHead(500).end('Berkas tidak tersedia. Jalankan npm ci.');
  }
}).listen(Number(process.env.PORT || 5901), '0.0.0.0', () => {
  console.log('Dashboard HydroCare: http://0.0.0.0:' + (process.env.PORT || 5901));
});
