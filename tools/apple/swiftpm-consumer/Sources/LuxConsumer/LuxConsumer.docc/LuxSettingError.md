# ``LuxConsumer/LuxSettingError``

Reports that a value was refused for a setting.

Thrown by the typed setters of ``LuxPlayer``. The engine validates every value against the settings schema, and the previous value stays in force. The error does not carry the refused value, which may be a secret.
