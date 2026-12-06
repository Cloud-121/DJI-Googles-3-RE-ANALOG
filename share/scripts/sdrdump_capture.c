#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#include <unistd.h>
#include <libusb-1.0/libusb.h>

#define OUT_PATH "/data/local/tmp/sdrdump_capture.bin"
#define LOG_PATH "/data/local/tmp/sdrdump_capture.log"

static libusb_device_handle *open_s2(libusb_context *ctx) {
    libusb_device **devs = NULL;
    libusb_device_handle *handle = NULL;
    ssize_t cnt = libusb_get_device_list(ctx, &devs);
    for (ssize_t i = 0; i < cnt; i++) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(devs[i], &desc) < 0) continue;
        if (desc.idVendor == 0x2ca3 && desc.idProduct == 0x1020) {
            if (libusb_open(devs[i], &handle) == 0) break;
            handle = NULL;
        }
    }
    if (devs) libusb_free_device_list(devs, 1);
    return handle;
}

static void logmsg(const char *fmt, ...) {
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    time_t t = time(NULL);
    struct tm tmv; localtime_r(&t, &tmv);
    fprintf(f, "[%02d:%02d:%02d] ", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    va_list ap; va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fprintf(f, "\n");
    fclose(f);
}

int main(int argc, char **argv) {
    long duration = 600; // default 10 minutes
    if (argc > 1) duration = atol(argv[1]);
    libusb_context *ctx = NULL;
    if (libusb_init(&ctx) < 0) { fprintf(stderr, "libusb init failed\n"); return 1; }
    logmsg("capture start, duration=%lds", duration);

    time_t t0 = time(NULL);
    unsigned char buf[65536];
    long total = 0;
    FILE *out = fopen(OUT_PATH, "ab");

    while (time(NULL) - t0 < duration) {
        libusb_device_handle *h = open_s2(ctx);
        if (!h) { usleep(500000); continue; }
        if (libusb_kernel_driver_active(h, 6) == 1)
            libusb_detach_kernel_driver(h, 6);
        if (libusb_claim_interface(h, 6) != 0) {
            logmsg("claim iface6 failed");
            libusb_close(h); usleep(500000); continue;
        }
        logmsg("claimed iface 6, reading...");
        while (time(NULL) - t0 < duration) {
            int transferred = 0;
            int r = libusb_bulk_transfer(h, 0x87, buf, sizeof(buf), &transferred, 200);
            if (r == 0 && transferred > 0) {
                if (out) { fwrite(buf, 1, transferred, out); fflush(out); }
                total += transferred;
                logmsg("READ %d bytes (total %ld)", transferred, total);
            } else if (r == LIBUSB_ERROR_NO_DEVICE || r == LIBUSB_ERROR_NOT_FOUND ||
                       r == LIBUSB_ERROR_ACCESS) {
                logmsg("device gone/err (%d), reopening", r);
                break;
            } else if (r != LIBUSB_ERROR_TIMEOUT) {
                logmsg("bulk read err %d, continuing", r);
                usleep(100000);
            }
        }
        libusb_release_interface(h, 6);
        libusb_close(h);
        logmsg("released, total so far %ld", total);
    }
    if (out) fclose(out);
    logmsg("capture end, total %ld bytes", total);
    printf("total: %ld bytes -> %s\n", total, OUT_PATH);
    return 0;
}
