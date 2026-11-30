/*
 * serial.h - termios serial port helpers shared by the host tools.
 *
 * Header-only (static functions) so each tool stays a single translation unit.
 * Define _DEFAULT_SOURCE before the first system include in the .c file.
 */
#ifndef SPPRO_HOST_SERIAL_H
#define SPPRO_HOST_SERIAL_H

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

/* Map a numeric baud rate to its termios constant, or 0 if unsupported. */
static speed_t serial_speed(int baud)
{
    switch (baud) {
    case 9600:   return B9600;
    case 19200:  return B19200;
    case 38400:  return B38400;
    case 57600:  return B57600;
    case 115200: return B115200;
    default:     return 0;
    }
}

/* Open `path` raw at `baud` 8N1 with no flow control. Reads return after
 * 0.2 s with 0 bytes when the line is idle. Returns the fd, or -1. */
static int serial_open(const char *path, int baud)
{
    struct termios tio;
    speed_t speed = serial_speed(baud);
    int fd;

    if (speed == 0) {
        fprintf(stderr, "unsupported baud rate %d\n", baud);
        return -1;
    }
    fd = open(path, O_RDWR | O_NOCTTY);
    if (fd < 0) { perror(path); return -1; }

    if (tcgetattr(fd, &tio) != 0) { perror("tcgetattr"); close(fd); return -1; }
    cfmakeraw(&tio);
    cfsetispeed(&tio, speed);
    cfsetospeed(&tio, speed);
    tio.c_cflag |= (CLOCAL | CREAD);
    tio.c_cflag &= ~CSTOPB;             /* 1 stop bit                */
    tio.c_cflag &= ~PARENB;             /* no parity                 */
    tio.c_cflag &= ~CRTSCTS;            /* no hardware flow control  */
    tio.c_cc[VMIN] = 0;                 /* non-blocking with timeout */
    tio.c_cc[VTIME] = 2;                /* 0.2 s read timeout        */
    if (tcsetattr(fd, TCSANOW, &tio) != 0) { perror("tcsetattr"); close(fd); return -1; }
    tcflush(fd, TCIOFLUSH);
    return fd;
}

/* Returns bytes read, 0 on timeout, -1 on error. */
static int serial_fd_read(int fd, uint8_t *buf, size_t len)
{
    ssize_t n = read(fd, buf, len);
    if (n < 0) {
        if (errno == EINTR || errno == EAGAIN) return 0;
        return -1;
    }
    return (int)n;
}

/* Returns bytes written, 0 if interrupted, -1 on error. */
static int serial_fd_write(int fd, const uint8_t *buf, size_t len)
{
    ssize_t n = write(fd, buf, len);
    if (n < 0) {
        if (errno == EINTR || errno == EAGAIN) return 0;
        return -1;
    }
    return (int)n;
}

#endif /* SPPRO_HOST_SERIAL_H */
