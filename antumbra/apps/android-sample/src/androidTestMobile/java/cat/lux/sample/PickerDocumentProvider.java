package cat.lux.sample;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Objects;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

public final class PickerDocumentProvider extends ContentProvider {
    static final String AUTHORITY = "cat.lux.sample.test.picker";
    static final long TIMEOUT_SECONDS = 15;

    private static final class Gate {
        final CountDownLatch opened = new CountDownLatch(1);
        final CountDownLatch released = new CountDownLatch(1);
    }

    private final ConcurrentHashMap<String, Gate> held = new ConcurrentHashMap<>();

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public String getType(Uri uri) {
        return "media".equals(uri.getPathSegments().get(0)) ? "video/mp4" : "text/vtt";
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] args, String sortOrder) {
        MatrixCursor cursor = new MatrixCursor(new String[] {OpenableColumns.DISPLAY_NAME});
        cursor.addRow(new Object[] {uri.getLastPathSegment()});
        return cursor;
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        checkCaller();
        if (!"r".equals(mode)) throw new FileNotFoundException("Read-only test fixture");
        try {
            ParcelFileDescriptor[] pipe = ParcelFileDescriptor.createPipe();
            Gate gate = held.get(uri.toString());
            new Thread(() -> writeDocument(uri, pipe[1], gate)).start();
            if (gate != null) gate.opened.countDown();
            return pipe[0];
        } catch (IOException error) {
            FileNotFoundException failure = new FileNotFoundException("Could not create fixture pipe");
            failure.initCause(error);
            throw failure;
        }
    }

    private void writeDocument(Uri uri, ParcelFileDescriptor output, Gate gate) {
        try (var stream = new ParcelFileDescriptor.AutoCloseOutputStream(output)) {
            if (gate != null && !gate.released.await(2 * TIMEOUT_SECONDS, TimeUnit.SECONDS)) return;
            switch (uri.getPathSegments().get(0)) {
                case "media" -> {
                    try (InputStream input = Objects.requireNonNull(getContext()).getAssets()
                            .open("conformance/frame_numbered.mp4")) {
                        byte[] buffer = new byte[8192];
                        int size;
                        while ((size = input.read(buffer)) != -1) {
                            stream.write(buffer, 0, size);
                        }
                    }
                }
                case "subtitles" -> stream.write(
                        "WEBVTT\n\n00:00.000 --> 00:30.000\nPicked subtitle\n"
                                .getBytes(StandardCharsets.UTF_8));
                default -> stream.write("invalid captions".getBytes(StandardCharsets.UTF_8));
            }
        } catch (InterruptedException error) {
            Thread.currentThread().interrupt();
        } catch (IOException error) {
            throw new IllegalStateException("Could not write the test document", error);
        }
    }

    @Override
    public Bundle call(String method, String arg, Bundle extras) {
        checkCaller();
        String key = Objects.requireNonNull(arg);
        Bundle result = new Bundle();
        switch (method) {
            case "hold" -> {
                if (held.putIfAbsent(key, new Gate()) != null) {
                    throw new IllegalStateException("Document is already held");
                }
            }
            case "await-open" -> {
                try {
                    result.putBoolean("opened", Objects.requireNonNull(held.get(key))
                            .opened.await(TIMEOUT_SECONDS, TimeUnit.SECONDS));
                } catch (InterruptedException error) {
                    Thread.currentThread().interrupt();
                }
            }
            case "release" -> {
                Gate gate = held.remove(key);
                if (gate != null) gate.released.countDown();
            }
            default -> throw new IllegalArgumentException("Unknown document fixture operation");
        }
        return result;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException();
    }

    private void checkCaller() {
        if (!"cat.lux.sample".equals(getCallingPackage())) {
            throw new SecurityException("Sample instrumentation only");
        }
    }
}
