# ``LuxConsumer/LuxPlayer/setSetting(_:for:)-(String,_)``

Sets the user-layer value of a setting by its key from a string value. A user value outranks the app value for the same key until ``LuxPlayer/resetUserSetting(for:)-(String)`` clears it. Throws when the key or the value is not valid.
