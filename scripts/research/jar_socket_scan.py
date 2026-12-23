"""List classes in a Java install that reference socket-server APIs (static read of jars, no Java run).

Usage: python -I jar_socket_scan.py <dir with jars>
"""
import io
import os
import sys
import zipfile

NEEDLES = [b"java/net/ServerSocket", b"java/net/DatagramSocket", b"java/net/MulticastSocket",
           b"java/nio/channels/ServerSocketChannel", b"java/nio/channels/DatagramChannel",
           b"java/rmi/registry/LocateRegistry", b"java/rmi/server/UnicastRemoteObject"]


def main():
    for base, _d, files in os.walk(sys.argv[1]):
        for f in files:
            if not f.endswith(".jar"):
                continue
            with zipfile.ZipFile(os.path.join(base, f)) as z:
                for n in z.namelist():
                    if not n.endswith(".class"):
                        continue
                    b = z.read(n)
                    hit = [x.decode().split("/")[-1] for x in NEEDLES if x in b]
                    if hit:
                        print(f"{f}\t{n[:-6]}\t{','.join(hit)}")


if __name__ == "__main__":
    main()
