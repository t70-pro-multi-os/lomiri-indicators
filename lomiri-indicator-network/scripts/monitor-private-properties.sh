dbus-monitor --session \
    "type=signal,
     sender='com.lomiri.connectivity1',
     path=/com/lomiri/connectivity1/Private,
     interface=org.freedesktop.DBus.Properties,
     member=PropertiesChanged"

