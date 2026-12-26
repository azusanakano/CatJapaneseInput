//! CATJLNX1 is the original Linux envelope: marker, nonce, authenticated
//! ciphertext of the shared history tag and uncompressed Rust payload.
use super::{start_profile, Profile, Status, Storage, Warning};
use crate::{guard, linux, Bytes};
use std::borrow::Cow;
use std::fs::{self, OpenOptions};
use std::io::{self, Read, Write};
use std::os::unix::fs::OpenOptionsExt;
use std::path::PathBuf;
use std::sync::Mutex;

const FORMAT: &[u8; 8] = b"CATJLNX1";
const NONCE: usize = 24;
const MAC: usize = 16;
const HEADER: usize = FORMAT.len() + NONCE;
const OVERHEAD: usize = HEADER + MAC;
type KeyProvider = unsafe extern "C" fn(bool, *mut u8) -> bool;

#[link(name = "sodium")]
unsafe extern "C" {
    fn sodium_init() -> i32;
    fn sodium_memzero(p: *mut u8, size: usize);
    fn randombytes_buf(p: *mut u8, size: usize);
    fn crypto_secretbox_easy(
        c: *mut u8,
        m: *const u8,
        len: u64,
        nonce: *const u8,
        key: *const u8,
    ) -> i32;
    fn crypto_secretbox_open_easy(
        m: *mut u8,
        c: *const u8,
        len: u64,
        nonce: *const u8,
        key: *const u8,
    ) -> i32;
}

struct Key([u8; 32]);

impl Drop for Key {
    fn drop(&mut self) {
        unsafe { sodium_memzero(self.0.as_mut_ptr(), self.0.len()) }
    }
}

struct EncryptedFile {
    path: PathBuf,
    keyring: KeyProvider,
}

impl EncryptedFile {
    fn temp_prefix(&self) -> &'static str {
        if self.path.extension().is_some_and(|ext| ext == "words") {
            ".catj-words-"
        } else {
            // This also covers pre-upgrade writes interrupted before rename.
            ".catj-"
        }
    }

    fn temp_name(&self, bytes: &[u8]) -> Option<String> {
        // The nonce is already public in the envelope. Use the same bytes to
        // identify interrupted writes even when the keyring is locked.
        let nonce = bytes.strip_prefix(FORMAT)?.first_chunk::<8>()?;
        let token = u64::from_le_bytes(*nonce);
        Some(format!("{}{token:016x}.tmp", self.temp_prefix()))
    }

    fn is_interrupted(&self, entry: &fs::DirEntry) -> io::Result<bool> {
        let name = entry.file_name();
        let Some(name) = name.to_str() else {
            return Ok(false);
        };
        if !name.starts_with(self.temp_prefix())
            || name.len() != self.temp_prefix().len() + 16 + ".tmp".len()
            || !name.ends_with(".tmp")
            || !entry.file_type()?.is_file()
        {
            return Ok(false);
        }
        let mut file = linux::open(&entry.path(), false, false)?;
        let meta = file.metadata()?;
        let mut header = [0; FORMAT.len() + 8];
        if !linux::owned_file(&meta) || meta.len() < header.len() as u64 {
            return Ok(false);
        }
        file.read_exact(&mut header)?;
        Ok(self.temp_name(&header).as_deref() == Some(name))
    }

    fn clear_interrupted(&self) -> io::Result<()> {
        let Some(dir) = self.path.parent() else {
            return Ok(());
        };
        let entries = match fs::read_dir(dir) {
            Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(()),
            result => result?,
        };
        for entry in entries {
            let entry = entry?;
            if self.is_interrupted(&entry)? {
                fs::remove_file(entry.path())?;
            }
        }
        Ok(())
    }

    fn load_key(&self, key: &mut Key, create: bool) -> bool {
        // Profile and word workers share a key. Never race initial creation
        // or request a replacement key while trying to restore a file.
        static ACCESS: Mutex<()> = Mutex::new(());
        let _access = ACCESS.lock().unwrap_or_else(|e| e.into_inner());
        unsafe { sodium_init() >= 0 && (self.keyring)(create, key.0.as_mut_ptr()) }
    }

    fn replace(&self, encrypted: &[u8]) -> io::Result<()> {
        // Create a private sibling and atomically rename it after all bytes
        // reach the file.
        let name = self
            .temp_name(encrypted)
            .ok_or(io::ErrorKind::InvalidData)?;
        let temp = self.path.with_file_name(name);
        let mut file = OpenOptions::new()
            .create_new(true)
            .write(true)
            .mode(0o600)
            .open(&temp)?;
        let result = file
            .write_all(encrypted)
            .and_then(|_| file.sync_all())
            .and_then(|_| fs::rename(&temp, &self.path));
        if result.is_err() {
            let _ = fs::remove_file(&temp);
        }
        result
    }
}

impl Storage for EncryptedFile {
    fn read(&self, limit: usize) -> Result<Vec<u8>, Status> {
        let mut file = linux::open(&self.path, false, false).map_err(|err| match err.kind() {
            io::ErrorKind::NotFound => Status::Missing,
            _ => Status::Retry,
        })?;
        let meta = file.metadata().map_err(|_| Status::Retry)?;
        let size = usize::try_from(meta.len()).map_err(|_| Status::Unsupported)?;
        if !linux::owned_file(&meta) || size <= OVERHEAD || size - OVERHEAD > limit {
            return Err(Status::Unsupported);
        }
        let mut data = vec![0; size];
        file.read_exact(&mut data).map_err(|_| Status::Retry)?;
        if !data.starts_with(FORMAT) {
            return Err(Status::Unsupported);
        }
        let mut key = Key([0; 32]);
        if !self.load_key(&mut key, false) {
            return Err(Status::Retry);
        }
        let (header, ciphertext) = data.split_at(HEADER);
        let mut plain = vec![0; ciphertext.len() - MAC];
        // SAFETY: the bounds above guarantee a complete nonce, MAC and
        // payload. The destination has precisely the decrypted length.
        let status = unsafe {
            crypto_secretbox_open_easy(
                plain.as_mut_ptr(),
                ciphertext.as_ptr(),
                ciphertext.len() as u64,
                header[FORMAT.len()..].as_ptr(),
                key.0.as_ptr(),
            )
        };
        if status != 0 {
            // A bad tag must not trigger an automatic overwrite.
            return Err(Status::Unsupported);
        }
        Ok(plain)
    }

    fn expand<'a>(&self, input: &'a [u8], capacity: usize) -> Result<Cow<'a, [u8]>, Status> {
        (input.len() <= capacity)
            .then_some(Cow::Borrowed(input))
            .ok_or(Status::Unsupported)
    }

    fn write(&self, tag: &[u8], body: &[u8], limit: usize) -> bool {
        let Some(size) = tag.len().checked_add(body.len()).filter(|&n| n <= limit) else {
            return false;
        };
        let mut key = Key([0; 32]);
        if !self.load_key(&mut key, true) {
            return false;
        }
        let mut data = Vec::with_capacity(OVERHEAD + size);
        data.extend_from_slice(FORMAT);
        data.resize(OVERHEAD, 0);
        data.extend_from_slice(tag);
        data.extend_from_slice(body);
        let (header, payload) = data.split_at_mut(HEADER);
        let nonce = &mut header[FORMAT.len()..];
        // libsodium allows in-place sealing with the leading MAC space.
        let status = unsafe {
            randombytes_buf(nonce.as_mut_ptr(), NONCE);
            let ptr = payload.as_mut_ptr();
            crypto_secretbox_easy(
                ptr,
                ptr.add(MAC),
                size as u64,
                nonce.as_ptr(),
                key.0.as_ptr(),
            )
        };
        if status != 0 {
            unsafe { sodium_memzero(payload.as_mut_ptr(), payload.len()) };
            return false;
        }
        self.replace(&data).is_ok()
    }

    fn clear(&self) -> bool {
        let deleted = match fs::remove_file(&self.path) {
            Ok(()) => true,
            Err(error) => error.kind() == io::ErrorKind::NotFound,
        };
        self.clear_interrupted().is_ok() && deleted
    }
}

extern "C" fn warn(_: Warning) {
    let _ = writeln!(
        io::stderr(),
        "CatJapaneseInput: history storage unavailable."
    );
}

#[no_mangle]
unsafe extern "C" fn catj_linux_history_new(
    path: Bytes,
    word_file: bool,
    keyring: KeyProvider,
) -> *mut Profile {
    guard(std::ptr::null_mut(), || {
        let suffix = if word_file { ".words" } else { "" };
        let path = unsafe { linux::path(path, suffix) };
        start_profile(EncryptedFile { path, keyring }, word_file, warn)
    })
}

#[cfg(test)]
mod tests {
    use super::super::{Contents, MAX_FILE, V1};
    use super::*;
    use std::os::unix::fs::{symlink, MetadataExt};

    unsafe extern "C" fn unlocked(_: bool, key: *mut u8) -> bool {
        unsafe { key.write_bytes(0x17, 32) };
        true
    }

    unsafe extern "C" fn locked(_: bool, _: *mut u8) -> bool {
        false
    }

    #[test]
    fn authenticated_history_survives_restart_and_rejects_damaged_files() {
        let path = linux::test_path("encrypted");
        let mut file = EncryptedFile {
            path: path.clone(),
            keyring: unlocked,
        };
        assert_eq!(file.read(MAX_FILE), Err(Status::Missing));
        let mut input = Contents::default();
        input.append("日本語", false);
        assert!(file.save(&input, false));
        let mut saved = fs::read(&path).unwrap();
        assert!(saved.starts_with(FORMAT));
        assert_eq!(fs::metadata(&path).unwrap().mode() & 0o777, 0o600);
        assert_eq!(file.restore(false).unwrap().text, input.text);
        assert_eq!(file.read(1), Err(Status::Unsupported));
        file.keyring = locked;
        assert_eq!(file.read(MAX_FILE), Err(Status::Retry));
        assert!(!file.save(&input, false));
        assert_eq!(fs::read(&path).unwrap(), saved);
        file.keyring = unlocked;
        saved[HEADER] ^= 1;
        fs::write(&path, &saved).unwrap();
        assert_eq!(file.read(MAX_FILE), Err(Status::Unsupported));
        assert!(file.clear() && file.clear());
        fs::remove_dir(path.parent().unwrap()).unwrap();
    }

    #[test]
    fn clear_removes_only_matching_interrupted_writes() {
        let path = linux::test_path("interrupted");
        let file = EncryptedFile {
            path: path.clone(),
            keyring: unlocked,
        };
        assert!(file.write(V1, "消去する".as_bytes(), MAX_FILE));
        // Recreate a crash after writing the encrypted sibling, before rename.
        let data = fs::read(&path).unwrap();
        let token = u64::from_le_bytes(data[8..16].try_into().unwrap());
        let orphan = path.with_file_name(format!(".catj-{token:016x}.tmp"));
        let other = path.with_file_name(format!(".catj-{:016x}.tmp", token ^ 1));
        fs::rename(&path, &orphan).unwrap();
        fs::write(&other, &data).unwrap();
        let words = EncryptedFile {
            path: path.with_extension("words"),
            keyring: locked,
        };
        let word_temp = path.with_file_name(words.temp_name(&data).unwrap());
        fs::write(&word_temp, &data).unwrap();
        assert!(words.clear());
        assert!(!word_temp.exists() && orphan.exists());
        assert!(file.clear());
        let removed = !orphan.exists();
        assert_eq!(fs::read(&other).unwrap(), data);
        if !removed {
            fs::remove_file(&orphan).unwrap();
        }
        fs::remove_file(&other).unwrap();
        fs::remove_dir(path.parent().unwrap()).unwrap();
        assert!(removed, "clear left an encrypted temporary file behind");
    }

    #[test]
    fn no_plaintext_fallback_and_no_link_traversal() {
        let path = linux::test_path("locked");
        let file = EncryptedFile {
            path: path.clone(),
            keyring: locked,
        };
        assert!(!file.write(V1, "秘密".as_bytes(), MAX_FILE));
        assert!(!path.exists());
        let other = path.with_extension("other");
        fs::write(&other, [b'X'; 128]).unwrap();
        symlink(&other, &path).unwrap();
        assert!(file.read(MAX_FILE).is_err());
        assert!(file.clear() && other.exists());
        fs::hard_link(&other, &path).unwrap();
        assert_eq!(file.read(MAX_FILE), Err(Status::Unsupported));
        assert!(file.clear());
        assert_eq!(fs::read(&other).unwrap(), [b'X'; 128]);
        fs::remove_file(other).unwrap();
        fs::remove_dir(path.parent().unwrap()).unwrap();
    }
}
