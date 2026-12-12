/*
 * nano7_avc.c -- the S5L8740 H.264 engine at 0x38f00000 (IRQ 35) as a sysbus device.
 * The behaviour lives in nano7_avcdec.c (plain C, tested on the host by
 * tools/avcdec-test.sh); this file only maps it and connects guest memory and the IRQ.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/log.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "qapi/error.h"
#include "qemu/module.h"
#include "exec/address-spaces.h"
#include "migration/vmstate.h"
#include "nano7_avc.h"
#include "nano7_avcdec.h"

typedef struct Nano7AvcState {
    SysBusDevice parent_obj;
    MemoryRegion mr;
    qemu_irq irq;
    AvcDec dec;
    int ok;
} Nano7AvcState;

OBJECT_DECLARE_SIMPLE_TYPE(Nano7AvcState, NANO7_AVC)

static int avc_fetch(void *o, uint32_t pa, uint8_t *b)
{
    (void)o;
    return address_space_read(&address_space_memory, pa, MEMTXATTRS_UNSPECIFIED, b, 1)
           == MEMTX_OK ? 0 : -1;
}

static int avc_store(void *o, uint32_t pa, const uint8_t *b, uint32_t n)
{
    (void)o;
    return address_space_write(&address_space_memory, pa, MEMTXATTRS_UNSPECIFIED, b, n)
           == MEMTX_OK ? 0 : -1;
}

static void avc_irq(void *o, int level)
{
    Nano7AvcState *s = o;
    qemu_set_irq(s->irq, level);
}

static uint64_t avc_read(void *opaque, hwaddr off, unsigned size)
{
    Nano7AvcState *s = opaque;
    return s->ok ? avcd_read(&s->dec, (uint32_t)off) : 0;
}

static void avc_write(void *opaque, hwaddr off, uint64_t v, unsigned size)
{
    Nano7AvcState *s = opaque;
    if (!s->ok) return;
    uint32_t before = s->dec.pictures + s->dec.multislice, err = s->dec.errors;
    avcd_write(&s->dec, (uint32_t)off, (uint32_t)v);
    if (s->dec.errors != err)
        qemu_log_mask(LOG_GUEST_ERROR, "nano7-avc: decode error (picture %u)\n", s->dec.pictures);
    if (s->dec.multislice && s->dec.pictures + s->dec.multislice != before && s->dec.multislice == 1)
        qemu_log_mask(LOG_UNIMP, "nano7-avc: picture with more than one slice; only one slice per picture is modelled\n");
}

static const MemoryRegionOps avc_ops = {
    .read = avc_read, .write = avc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void avc_reset(DeviceState *dev)
{
    Nano7AvcState *s = NANO7_AVC(dev);
    if (s->ok) avcd_reset(&s->dec);
}

static void avc_realize(DeviceState *dev, Error **errp)
{
    Nano7AvcState *s = NANO7_AVC(dev);
    s->ok = avcd_init(&s->dec, avc_fetch, avc_store, avc_irq, s) == 0;
    if (!s->ok)
        qemu_log_mask(LOG_UNIMP, "nano7-avc: libavcodec H.264 decoder unavailable, engine inert\n");
}

static void avc_init(Object *obj)
{
    Nano7AvcState *s = NANO7_AVC(obj);
    memory_region_init_io(&s->mr, obj, &avc_ops, s, TYPE_NANO7_AVC, AVCD_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->mr);
    sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->irq);
}

/* Save states keep the register file (buffer table, results). The host decoder's
 * reference pictures are not saved: after a restore, decoding resumes cleanly only
 * from the next IDR picture. */
static const VMStateDescription vmstate_avc = {
    .name = TYPE_NANO7_AVC, .version_id = 1, .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(dec.regs, Nano7AvcState, AVCD_SIZE / 4),
        VMSTATE_END_OF_LIST()
    },
};

static void avc_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    dc->realize = avc_realize;
    dc->reset = avc_reset;
    dc->vmsd = &vmstate_avc;
    dc->desc = "S5L8740 H.264 engine (host libavcodec)";
}

static const TypeInfo avc_info = {
    .name = TYPE_NANO7_AVC, .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(Nano7AvcState), .instance_init = avc_init,
    .class_init = avc_class_init,
};

static void avc_register(void) { type_register_static(&avc_info); }
type_init(avc_register)

void nano7_avc_attach(MemoryRegion *parent, hwaddr base, qemu_irq irq)
{
    DeviceState *dev = qdev_new(TYPE_NANO7_AVC);
    SysBusDevice *bus = SYS_BUS_DEVICE(dev);
    sysbus_realize_and_unref(bus, &error_fatal);
    sysbus_connect_irq(bus, 0, irq);
    memory_region_add_subregion_overlap(parent, base, sysbus_mmio_get_region(bus, 0), 0);
}
