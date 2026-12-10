#!/usr/bin/env python3
# List USB product IDs present on the bus (05ac = Apple).
# 0x1293 / 0x1337 = our N31 kernel, 0x1267 = mass-storage (RetailOS) mode.
import usb.core
found = []
for pid in (0x1337, 0x1293, 0x1267, 0x1268, 0x1269, 0x1004):
    try:
        if usb.core.find(idVendor=0x05AC, idProduct=pid) is not None:
            found.append(hex(pid))
    except Exception:
        pass
print(",".join(found) if found else "none")
