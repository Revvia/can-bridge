#pragma once

// The registers of the chip's USB part, as far as src/usb_driver.c uses them. The bits are the
// ones of soc/usb_reg.h.

#include <cstdint>

// For the count of locks
#include <driver/gpio.h>

inline int flagReads;

// Writing a 1 clears the bit.
struct FlagRegister {
    uint32_t value;
    operator uint32_t() const volatile {
        flagReads++;
        return value;
    }
    void operator=(uint32_t bits) volatile { value &= ~bits; }
    void operator|=(uint32_t bits) volatile { value &= ~(value | bits); }
};

// The task and the interrupt both change it, so only one of them may at a time.
struct SharedRegister {
    uint32_t value;
    bool changedUnlocked;
    void operator|=(uint32_t bits) { set(value | bits); }
    void operator&=(uint32_t bits) { set(value & bits); }

private:
    void set(uint32_t bits) {
        changedUnlocked |= locked != 1;
        value = bits;
    }
};

// Every use takes a word off.
struct Fifo {
    uint32_t word;
    int used;
    operator volatile uint32_t *() {
        used++;
        return &word;
    }
};

// As the chip does it: flushing is done at once.
struct ResetRegister {
    uint32_t value;
    uint32_t flushed;
    operator uint32_t() const { return value; }
    void operator=(uint32_t bits) { value = bits; }
    void operator&=(uint32_t bits) { value &= bits; }
    void operator|=(uint32_t bits) {
        constexpr uint32_t kFlush = 1 << 5;
        value = (value | bits) & ~kFlush;

        if (bits & kFlush) {
            flushed = value >> 6 & 0x1F;
        }
    }
};

enum { USB_IN_EP_NUM = 7, USB_OUT_EP_NUM = 7 };

struct usb_in_endpoint_t {
    uint32_t diepctl;
    FlagRegister diepint;
    uint32_t dieptsiz;
};

struct usb_out_endpoint_t {
    uint32_t doepctl;
    FlagRegister doepint;
    uint32_t doeptsiz;
};

struct FakeUsb {
    uint32_t gotgctl, gahbcfg, gusbcfg, gintmsk, grxstsp, grxfsiz, gnptxfsiz;
    FlagRegister gotgint, gintsts;
    ResetRegister grstctl;
    uint32_t dieptxf[4];
    uint32_t dcfg, dctl, dsts, diepmsk, doepmsk, daint, daintmsk;
    SharedRegister dtknqr4_fifoemptymsk;
    usb_in_endpoint_t in_ep_reg[USB_IN_EP_NUM];
    usb_out_endpoint_t out_ep_reg[USB_OUT_EP_NUM];
    Fifo fifo[16];
};

struct FakeUsbWrap {
    struct {
        uint32_t val;
    } date;
};

inline FakeUsb USB0;
inline FakeUsbWrap USB_WRAP;

#define USB_BCNT_M 0x7FF0u
#define USB_BCNT_S 0x4u
#define USB_BVALIDOVEN_M 0x40u
#define USB_BVALIDOVVAL_M 0x80u
#define USB_CGOUTNAK_M 0x400u
#define USB_CHNUM_M 0xFu
#define USB_CHNUM_S 0x0u
#define USB_CNAK0_M 0x4000000u
#define USB_CURMOD_INT_M 0x1u
#define USB_DEVADDR_M 0x7F0u
#define USB_DEVADDR_S 0x4u
#define USB_DEVADDR_V 0x7Fu
#define USB_DISCONNINT_M 0x20000000u
#define USB_DISCONNINTMSK_M 0x20000000u
#define USB_DI_SETD0PID1 0x10000000u
#define USB_DI_SETD0PID1_M 0x10000000u
#define USB_DI_SETD0PID1_S 0x1Cu
#define USB_DI_SNAK1_M 0x8000000u
#define USB_DI_XFERCOMPLMSK_M 0x1u
#define USB_DO_SETD0PID1_M 0x10000000u
#define USB_DO_SNAK0_M 0x8000000u
#define USB_D_CNAK0 0x4000000u
#define USB_D_CNAK1_M 0x4000000u
#define USB_D_EPDIS1_M 0x40000000u
#define USB_D_EPDISBLD0_M 0x2u
#define USB_D_EPENA0 0x80000000u
#define USB_D_EPENA1_M 0x80000000u
#define USB_D_EPTYPE0_M 0xC0000u
#define USB_D_EPTYPE1_M 0xC0000u
#define USB_D_EPTYPE1_S 0x12u
#define USB_D_INEPNAKEFF0_M 0x40u
#define USB_D_MPS0_M 0x3u
#define USB_D_MPS0_V 0x3u
#define USB_D_MPS1_M 0x3u
#define USB_D_PKTCNT0_S 0x13u
#define USB_D_STALL0_M 0x200000u
#define USB_D_STALL1_M 0x200000u
#define USB_D_TIMEOUT0_M 0x8u
#define USB_D_TXFEMP0_M 0x80u
#define USB_D_TXFNUM1_M 0x3C00000u
#define USB_D_TXFNUM1_S 0x16u
#define USB_D_TXFNUM1_V 0xFu
#define USB_D_USBACTEP1_M 0x8000u
#define USB_D_XFERCOMPL0_M 0x1u
#define USB_D_XFERSIZE0_S 0x0u
#define USB_ENUMDONEMSK_M 0x2000u
#define USB_ENUMDONE_M 0x2000u
#define USB_ENUMSPD_S 0x1u
#define USB_ENUMSPD_V 0x3u
#define USB_EOPF_M 0x8000u
#define USB_EPDIS0_M 0x40000000u
#define USB_EPDISBLD0_M 0x2u
#define USB_EPENA0_M 0x80000000u
#define USB_EPMIS_M 0x20000u
#define USB_EPTYPE1_M 0xC0000u
#define USB_EPTYPE1_S 0x12u
#define USB_ERLYSUSPMSK_M 0x400u
#define USB_ERLYSUSP_M 0x400u
#define USB_FETSUSP_M 0x400000u
#define USB_FORCEDEVMODE_M 0x40000000u
#define USB_GINNAKEFF_M 0x40u
#define USB_GLBLLNTRMSK_M 0x1u
#define USB_GOUTNAKEFF 0x80u
#define USB_GOUTNAKEFF_M 0x80u
#define USB_IEPINTMSK_M 0x40000u
#define USB_IEPINT_M 0x40000u
#define USB_INCOMPIP_M 0x200000u
#define USB_INCOMPISOIN_M 0x100000u
#define USB_INEPMSK0_M 0x1u
#define USB_ISOOUTDROP_M 0x4000u
#define USB_MODEMISMSK_M 0x2u
#define USB_MODEMIS_M 0x2u
#define USB_MPS1_S 0x0u
#define USB_NPTXFDEP_S 0x10u
#define USB_NPTXFEMPLVL_M 0x80u
#define USB_NPTXFEMP_M 0x20u
#define USB_NZSTSOUTHSHK_M 0x4u
#define USB_OEPINTMSK_M 0x80000u
#define USB_OEPINT_M 0x80000u
#define USB_OTGINTMSK_M 0x4u
#define USB_OTGINT_M 0x4u
#define USB_OUTEPMSK0_M 0x10000u
#define USB_PKTCNT0_M 0x80000u
#define USB_PKTSTS_M 0x1E0000u
#define USB_PKTSTS_S 0x11u
#define USB_PTXFEMP_M 0x4000000u
#define USB_RESETDETMSK_M 0x800000u
#define USB_RESETDET_M 0x800000u
#define USB_RMTWKUPSIG_M 0x1u
#define USB_RXFLVIMSK_M 0x10u
#define USB_RXFLVI_M 0x10u
#define USB_SESENDDET_M 0x4u
#define USB_SETUP0 0x8u
#define USB_SETUP0_M 0x8u
#define USB_SETUPMSK_M 0x8u
#define USB_SFTDISCON_M 0x2u
#define USB_SGOUTNAK_M 0x200u
#define USB_SOFMSK_M 0x8u
#define USB_SOF_M 0x8u
#define USB_STALL0_M 0x200000u
#define USB_STALL1_M 0x200000u
#define USB_STUPPKTRCVD0_M 0x8000u
#define USB_SUPCNT0_M 0x60000000u
#define USB_TIMEOUTMSK_M 0x8u
#define USB_TXFFLSH 0x20u
#define USB_TXFFLSH_M 0x20u
#define USB_TXFNUM_M 0x7C0u
#define USB_TXFNUM_S 0x6u
#define USB_USBACTEP1_M 0x8000u
#define USB_USBRSTMSK_M 0x1000u
#define USB_USBRST_M 0x1000u
#define USB_USBSUSPMSK_M 0x800u
#define USB_USBSUSP_M 0x800u
#define USB_VBVALIDOVVAL_M 0x8u
#define USB_WKUPINTMSK_M 0x80000000u
#define USB_WKUPINT_M 0x80000000u
#define USB_XFERCOMPL0_M 0x1u
#define USB_XFERCOMPLMSK 0x1u
#define USB_XFERSIZE0_S 0x0u
#define USB_XFERSIZE0_V 0x7Fu
