# HTTP authentication

Checks the lifecycle of an authentication request and its frame.
Requires a host C++ compiler supporting AddressSanitizer and UBSan.

```sh
python3 Tools/Symbian/tests/http-auth/run-frame.py
```

Passing checks accept Basic/Digest credentials, propagate Cancel and release the
prompt when the request or frame closes.

For the integrated browser flow, open a controlled Basic or Digest endpoint,
enter valid credentials and verify its response. Repeat with Cancel and check
that the load stops. Password input uses the native masked field.
