#!/bin/sh

cat GSM.ftr > /sys/bus/iio/devices/iio:device0/filter_fir_config

echo 1 > /sys/bus/iio/devices/iio:device0/in_out_voltage_filter_fir_en


# iio_attr -a -d ad9361-phy filter_fir_config (покажет коэффициенты)
# iio_attr -a -c ad9361-phy voltage0 filter_fir_en (покажет 1 если включен).