#!/bin/sh
dbus-send --session --print-reply           \
    --dest=com.lomiri.connectivity1         \
    /com/lomiri/connectivity1/Private       \
    org.freedesktop.DBus.Properties.Get     \
    string:com.lomiri.connectivity1.Private \
    string:SimForMobileData
