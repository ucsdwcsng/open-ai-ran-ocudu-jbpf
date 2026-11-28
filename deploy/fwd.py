#!/usr/bin/env python3
# TCP forwarder: jrtc-ctl hardcodes 127.0.0.1:30450 -> gNB jbpf proxy.
import socket, threading, sys
LISTEN=("127.0.0.1",30450); TARGET=("srs-gnb-du1-proxy.ran.svc.cluster.local",30450)
def pipe(a,b):
    try:
        while True:
            d=a.recv(65536)
            if not d: break
            b.sendall(d)
    except Exception: pass
    finally:
        for s in (a,b):
            try: s.shutdown(socket.SHUT_RDWR)
            except Exception: pass
def handle(c):
    try:
        u=socket.create_connection(TARGET)
    except Exception as e:
        c.close(); return
    threading.Thread(target=pipe,args=(c,u),daemon=True).start()
    threading.Thread(target=pipe,args=(u,c),daemon=True).start()
srv=socket.socket(socket.AF_INET,socket.SOCK_STREAM)
srv.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
srv.bind(LISTEN); srv.listen(64)
print("fwd 127.0.0.1:30450 -> %s:%d"%TARGET,flush=True)
while True:
    c,_=srv.accept(); threading.Thread(target=handle,args=(c,),daemon=True).start()
