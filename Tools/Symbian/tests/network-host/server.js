// Servers for test.sh: node server.js KEY CERT BASEPORT. HTTP/2 over TLS on BASEPORT, HTTP/1.1
// over TLS on +1, HTTP/1.1 on +2, raw replies on +3, a proxy on +4.
const http = require('http'), https = require('https'), http2 = require('http2'), net = require('net'), fs = require('fs');
const [key, cert] = process.argv.slice(2, 4).map(name => fs.readFileSync(name));
const base = +process.argv[4];

const pattern = Buffer.alloc(1 << 20);
for (let i = 0; i < pattern.length; ++i)
    pattern[i] = (i * 31 + (i >> 8)) & 255;

let refusals = 0, goaways = 0;
function answer(request, response) {
    const url = new URL(request.url, 'http://x');
    const size = +(url.searchParams.get('n') || 0);
    switch (url.pathname) {
    case '/size':
        response.writeHead(200, { 'content-length': size });
        send(response, size);
        return;
    case '/abort':
    case '/chunked':
        response.writeHead(200);
        send(response, size);
        return;
    case '/slow': // in ten parts
        response.writeHead(200);
        for (let i = 0; i < 10; ++i)
            setTimeout(() => i < 9 ? response.write(pattern.subarray(0, 1000)) : response.end(pattern.subarray(0, 1000)), i * 30);
        return;
    case '/echo': {
        let total = 0;
        request.on('data', data => total += data.length);
        request.on('end', () => response.end(`${request.method} ${total} ${request.headers['content-length']}`));
        return;
    }
    case '/early': // before the request's body
        response.writeHead(413);
        response.end('no');
        return;
    case '/none':
        response.writeHead(204);
        response.end();
        return;
    case '/headers': {
        const headers = {};
        for (let i = 0; i < 100; ++i)
            headers['x-' + i] = 'v'.repeat(200);
        response.writeHead(200, headers);
        response.end('ok');
        return;
    }
    case '/close':
        response.writeHead(200, { connection: 'close' });
        response.end('bye');
        return;
    case '/cut':
        response.writeHead(200, { 'content-length': 1000 });
        response.write('x');
        setTimeout(() => request.socket.destroy ? request.socket.destroy() : 0, 50);
        return;
    case '/hints':
        response.writeEarlyHints({ link: '</a.css>; rel=preload' });
        response.end('hints');
        return;
    case '/refuse': // the first time
        if (request.stream && refusals++ % 2 == 0) {
            request.stream.close(http2.constants.NGHTTP2_REFUSED_STREAM);
            return;
        }
        response.end('taken');
        return;
    case '/reset':
        if (request.stream)
            request.stream.close(http2.constants.NGHTTP2_INTERNAL_ERROR);
        else
            request.socket.destroy();
        return;
    case '/goaway':
        if (request.stream && goaways++ % 2 == 0)
            request.stream.session.goaway(0, request.stream.id);
        response.end('gone');
        return;
    }
    response.writeHead(404);
    response.end('nothing');
}
function send(response, size) {
    let left = size;
    const next = () => {
        while (left > 0) {
            const part = pattern.subarray(0, Math.min(left, pattern.length));
            left -= part.length;
            if (!response.write(part) && left > 0) {
                response.once('drain', next);
                return;
            }
        }
        response.end();
    };
    next();
}

http2.createSecureServer({ key, cert, allowHTTP1: true, settings: { maxConcurrentStreams: 20 } }, answer).listen(base);
https.createServer({ key, cert }, answer).listen(base + 1);
http.createServer(answer).listen(base + 2);

const raw = {
    '/plain': 'HTTP/1.0 200 OK\r\n\r\nuntil the end',
    '/lf': 'HTTP/1.1 200 OK\nContent-Length: 2\n\nok',
    '/noreason': 'HTTP/1.1 200\r\nContent-Length: 2\r\n\r\nok',
    '/chunkext': 'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3;a=b\r\nabc\r\n0\r\nTrailer: x\r\n\r\n',
    '/both': 'HTTP/1.1 200 OK\r\nContent-Length: 99\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n0\r\n\r\n',
    '/twice': 'HTTP/1.1 200 OK\r\nContent-Length: 2, 2\r\nContent-Length: 2\r\n\r\nok',
    '/differ': 'HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\nok',
    '/garbage': 'SSH-2.0-nothing\r\n\r\n',
    '/empty': '',
    '/badchunk': 'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\nabc\r\n0\r\n\r\n',
    '/shortchunk': 'HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10\r\nabc',
    '/continue': 'HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok',
    '/folded': 'HTTP/1.1 200 OK\r\nX-A: b\r\n  c\r\nContent-Length: 2\r\n\r\nok',
    '/304': 'HTTP/1.1 304 Not Modified\r\nContent-Length: 500\r\n\r\n',
};
net.createServer(socket => {
    let text = '', served = 0;
    socket.on('error', () => { });
    socket.on('data', data => {
        text += data;
        let end;
        while ((end = text.indexOf('\r\n\r\n')) >= 0) {
            const path = text.split(' ')[1];
            text = text.slice(end + 4);
            if (path == '/once') { // answers one request on each connection, then vanishes
                if (served++)
                    socket.destroy();
                else
                    socket.write('HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nonce');
                continue;
            }
            const reply = raw[path] ?? 'HTTP/1.1 404 x\r\nContent-Length: 0\r\n\r\n';
            // In small parts, to cross every boundary.
            const step = 1 + Math.floor(Math.random() * 9);
            for (let i = 0; i < reply.length; i += step)
                socket.write(reply.slice(i, i + step));
            socket.end();
        }
    });
}).listen(base + 3);

const proxy = http.createServer((request, response) => {
    const url = new URL(request.url);
    const forward = http.request({ host: url.hostname, port: url.port, path: url.pathname + url.search, method: request.method, headers: request.headers }, reply => {
        response.writeHead(reply.statusCode, reply.headers);
        reply.pipe(response);
        reply.on('error', () => response.destroy());
    });
    forward.on('error', () => response.destroy());
    response.on('close', () => forward.destroy());
    request.pipe(forward);
});
proxy.on('connect', (request, socket) => {
    const [host, port] = request.url.split(':');
    const target = net.connect(+port, host, () => {
        socket.write('HTTP/1.1 200 Connection established\r\n\r\n');
        target.pipe(socket).pipe(target);
    });
    for (const end of [socket, target])
        end.on('error', () => { socket.destroy(); target.destroy(); });
});
proxy.listen(base + 4, () => console.log('ready'));
