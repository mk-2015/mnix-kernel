#include <serial/serial.h>

/* Standard PC UART I/O base ports */
#define COM1_PORT 0x3F8
#define COM2_PORT 0x2F8
#define COM3_PORT 0x3E8
#define COM4_PORT 0x2E8

/* UART 16550 register offsets relative to base I/O port */
#define REG_DATA        0 /* DLAB=0: THR (write) / RBR (read) */
#define REG_IER         1 /* DLAB=0: Interrupt Enable Register */
#define REG_DLL         0 /* DLAB=1: Divisor Latch Low */
#define REG_DLH         1 /* DLAB=1: Divisor Latch High */
#define REG_FCR         2 /* FIFO Control Register */
#define REG_LCR         3 /* Line Control Register */
#define REG_MCR         4 /* Modem Control Register */
#define REG_LSR         5 /* Line Status Register */

/* LCR bits */
#define LCR_8N1         0x03 /* 8 data bits, no parity, 1 stop bit */
#define LCR_DLAB        0x80 /* Divisor Latch Access Bit */

/* FCR bits */
#define FCR_ENABLE_FIFO 0x01
#define FCR_CLEAR_RX    0x02
#define FCR_CLEAR_TX    0x04
#define FCR_TRIG_14     0xC0

/* MCR bits */
#define MCR_DTR         0x01
#define MCR_RTS         0x02
#define MCR_OUT2        0x08 /* Required on PC hardware to route UART IRQ */
#define MCR_LOOPBACK    0x10

/* LSR bits */
#define LSR_DATA_READY  0x01
#define LSR_TX_EMPTY    0x20 /* Transmitter Holding Register Empty */

struct uart16550_dev {
    uint16_t port;
};

static uint16_t uart_port_of(const struct serial_port *dev)
{
    const struct uart16550_dev *u = (const struct uart16550_dev *)dev->priv;
    return u->port;
}

static bool uart16550_hw_init(uint16_t port)
{
    /* Disable all UART interrupts during setup */
    outb(port + REG_IER, 0x00);

    /* Enable DLAB and set baud divisor to 1 -> 115200 baud (115200 / divisor) */
    outb(port + REG_LCR, LCR_DLAB);
    outb(port + REG_DLL, 0x01);
    outb(port + REG_DLH, 0x00);

    /* Configure 8N1 and clear DLAB */
    outb(port + REG_LCR, LCR_8N1);

    /* Enable and clear FIFOs */
    outb(port + REG_FCR, FCR_ENABLE_FIFO | FCR_CLEAR_RX | FCR_CLEAR_TX | FCR_TRIG_14);

    /* Enable loopback test */
    outb(port + REG_MCR, MCR_LOOPBACK | MCR_DTR | MCR_RTS | MCR_OUT2);
    outb(port + REG_DATA, 0xAE);
    if (inb(port + REG_DATA) != 0xAE) {
        /* Restore normal mode before reporting absent/faulty UART */
        outb(port + REG_MCR, MCR_DTR | MCR_RTS | MCR_OUT2);
        return false;
    }

    /* Switch back to normal operation */
    outb(port + REG_MCR, MCR_DTR | MCR_RTS | MCR_OUT2);
    return true;
}

void uart16550_init(void);
SERIAL_PROBE(uart16550_init)

static bool uart16550_op_can_read(struct serial_port *dev)
{
    if (!dev || !dev->priv) {
        return false;
    }
    uint16_t port = uart_port_of(dev);
    return (inb(port + REG_LSR) & LSR_DATA_READY) != 0;
}

static char uart16550_op_read_char(struct serial_port *dev)
{
    uint16_t port = uart_port_of(dev);
    while (!uart16550_op_can_read(dev)) {
        cpu_relax();
    }
    return (char)inb(port + REG_DATA);
}

static bool uart16550_op_can_write(struct serial_port *dev)
{
    if (!dev || !dev->priv) {
        return false;
    }
    uint16_t port = uart_port_of(dev);
    return (inb(port + REG_LSR) & LSR_TX_EMPTY) != 0;
}

static void uart16550_op_write_char(struct serial_port *dev, char c)
{
    if (!dev || !dev->priv) {
        return;
    }
    uint16_t port = uart_port_of(dev);
    while (!uart16550_op_can_write(dev)) {
        cpu_relax();
    }
    outb(port + REG_DATA, (uint8_t)c);
}

static const struct serial_ops uart16550_ops = {
    .can_read = uart16550_op_can_read,
    .read_char = uart16550_op_read_char,
    .can_write = uart16550_op_can_write,
    .write_char = uart16550_op_write_char,
};


/* Static instances for standard COM1..COM4 ports */
static struct uart16550_dev com_hw[4] = {
    { .port = COM1_PORT },
    { .port = COM2_PORT },
    { .port = COM3_PORT },
    { .port = COM4_PORT },
};

static struct serial_port com_ports[4] = {
    { .name = "com1", .ops = &uart16550_ops, .priv = &com_hw[0], .initialized = false },
    { .name = "com2", .ops = &uart16550_ops, .priv = &com_hw[1], .initialized = false },
    { .name = "com3", .ops = &uart16550_ops, .priv = &com_hw[2], .initialized = false },
    { .name = "com4", .ops = &uart16550_ops, .priv = &com_hw[3], .initialized = false },
};

void uart16550_init(void)
{
    for (size_t i = 0; i < 4; i++) {
        if (uart16550_hw_init(com_hw[i].port)) {
            com_ports[i].initialized = true;
            serial_register(&com_ports[i]);
        }
    }
}
