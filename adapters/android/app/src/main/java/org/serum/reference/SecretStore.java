package org.serum.reference;

import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;

import java.nio.charset.StandardCharsets;
import java.security.Key;
import java.security.KeyStore;
import java.util.Arrays;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

final class SecretStore {
    private static final String ALIAS = "serum.reference.secret";
    private static final String KEY_PREFIX = "secret.";
    private static final String CIPHER = "AES/GCM/NoPadding";
    private static final int IV_BYTES = 12;
    private static final int TAG_BITS = 128;
    private static final int MIN_BLOB_BYTES = IV_BYTES + (TAG_BITS / 8);

    private final SharedPreferences store;

    SecretStore(SharedPreferences store) {
        this.store = store;
    }

    private SecretKey key() throws Exception {
        KeyStore keys = KeyStore.getInstance("AndroidKeyStore");
        keys.load(null);
        Key existing = keys.getKey(ALIAS, null);
        if (existing instanceof SecretKey) {
            return (SecretKey) existing;
        }
        KeyGenerator generator = KeyGenerator.getInstance(
                KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(
                ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setKeySize(256)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setRandomizedEncryptionRequired(true)
                .build());
        return generator.generateKey();
    }

    synchronized void put(String name, String value) throws Exception {
        requireKey(name);
        if (value == null) throw new IllegalArgumentException("Secret value is missing");
        Cipher cipher = Cipher.getInstance(CIPHER);
        cipher.init(Cipher.ENCRYPT_MODE, key());
        byte[] iv = cipher.getIV();
        if (iv == null || iv.length != IV_BYTES) {
            throw new IllegalStateException("Unexpected GCM IV length");
        }
        byte[] ciphertext = cipher.doFinal(value.getBytes(StandardCharsets.UTF_8));
        byte[] combined = new byte[iv.length + ciphertext.length];
        System.arraycopy(iv, 0, combined, 0, iv.length);
        System.arraycopy(ciphertext, 0, combined, iv.length, ciphertext.length);
        if (!store.edit().putString(KEY_PREFIX + name,
                Base64.encodeToString(combined, Base64.NO_WRAP)).commit()) {
            throw new IllegalStateException("Could not save secret");
        }
    }

    synchronized String get(String name) throws Exception {
        requireKey(name);
        String encoded = store.getString(KEY_PREFIX + name, null);
        if (encoded == null) throw new IllegalStateException("Secret not found");
        byte[] combined = Base64.decode(encoded, Base64.NO_WRAP);
        if (combined.length < MIN_BLOB_BYTES) {
            throw new IllegalStateException("Invalid secret");
        }
        Cipher cipher = Cipher.getInstance(CIPHER);
        cipher.init(Cipher.DECRYPT_MODE, key(),
                new GCMParameterSpec(TAG_BITS, Arrays.copyOf(combined, IV_BYTES)));
        return new String(cipher.doFinal(combined, IV_BYTES, combined.length - IV_BYTES),
                StandardCharsets.UTF_8);
    }

    synchronized void delete(String name) {
        requireKey(name);
        if (!store.edit().remove(KEY_PREFIX + name).commit()) {
            throw new IllegalStateException("Could not delete secret");
        }
    }

    private static void requireKey(String name) {
        if (name == null || name.isEmpty()) {
            throw new IllegalArgumentException("Secret key is missing");
        }
    }
}
