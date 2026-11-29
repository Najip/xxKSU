use anyhow::{Result, ensure};
use std::io::{Read, Seek, SeekFrom};

pub fn get_apk_signature(apk: &str) -> Result<(u32, String)> {
    let mut buffer = [0u8; 0x10];
    let mut size4 = [0u8; 4];
    let mut size8 = [0u8; 8];
    let mut size_of_block = [0u8; 8];

    let mut f = std::fs::File::open(apk)?;

    let mut i = 0;
    loop {
        let mut n = [0u8; 2];
        f.seek(SeekFrom::End(-i - 2))?;
        f.read_exact(&mut n)?;

        let n = u16::from_le_bytes(n);
        if i64::from(n) == i {
            f.seek(SeekFrom::Current(-22))?;
            f.read_exact(&mut size4)?;

            if u32::from_le_bytes(size4) ^ 0xcafe_babe_u32 == 0xccfb_f1ee_u32 {
                if i > 0 {
                    println!("warning: comment length is {i}");
                }
                break;
            }
        }

        ensure!(i < 0xffff, "not a zip file");

        i += 1;
    }

    f.seek(SeekFrom::Current(12))?;
    // offset
    f.read_exact(&mut size4)?;
    let cd_offset = u64::from(u32::from_le_bytes(size4));
    let magic_pos = cd_offset
        .checked_sub(0x18)
        .ok_or_else(|| anyhow::anyhow!("Invalid central directory offset"))?;
    f.seek(SeekFrom::Start(magic_pos))?;

    f.read_exact(&mut size8)?;
    f.read_exact(&mut buffer)?;

    ensure!(&buffer == b"APK Sig Block 42", "Can not found sig block");

    let sig_block_size = u64::from_le_bytes(size8);
    let total_sig_len = sig_block_size
        .checked_add(0x8)
        .ok_or_else(|| anyhow::anyhow!("Invalid signing block size"))?;
    let pos = cd_offset
        .checked_sub(total_sig_len)
        .ok_or_else(|| anyhow::anyhow!("Invalid signing block position"))?;
    f.seek(SeekFrom::Start(pos))?;
    f.read_exact(&mut size_of_block)?;

    ensure!(size_of_block == size8, "not a signed apk");

    let mut v2_signing: Option<(u32, String)> = None;
    let mut v3_signing_exist = false;
    let mut v3_1_signing_exist = false;

    loop {
        let mut id = [0u8; 4];
        let mut offset = 4u32;

        f.read_exact(&mut size8)?; // sequence length
        if size8 == size_of_block {
            break;
        }
        let pair_len = u64::from_le_bytes(size8);
        ensure!(pair_len >= 4, "Invalid signing block pair length");

        f.read_exact(&mut id)?; // id

        let id = u32::from_le_bytes(id);
        if id == 0x7109_871a_u32 {
            ensure!(v2_signing.is_none(), "Duplicate v2 signature block found!");
            v2_signing = Some(calc_cert_sha256(&mut f, &mut size4, &mut offset)?);
        } else if id == 0xf053_68c0_u32 {
            // v3 signature scheme
            v3_signing_exist = true;
        } else if id == 0x1b93_ad61_u32 {
            // v3.1 signature scheme: credits to vvb2060
            v3_1_signing_exist = true;
        }

        let remaining = pair_len
            .checked_sub(u64::from(offset))
            .ok_or_else(|| anyhow::anyhow!("Signing block pair overflow"))?;
        let skip = i64::try_from(remaining)
            .map_err(|_| anyhow::anyhow!("Signing block skip overflow"))?;
        f.seek(SeekFrom::Current(skip))?;
    }

    if v3_signing_exist || v3_1_signing_exist {
        return Err(anyhow::anyhow!("Unexpected v3 signature found!"));
    }

    v2_signing.ok_or_else(|| anyhow::anyhow!("No signature found!"))
}

const MAX_CERT_LEN: u32 = 16 * 1024 * 1024;

fn calc_cert_sha256(
    f: &mut std::fs::File,
    size4: &mut [u8; 4],
    offset: &mut u32,
) -> Result<(u32, String)> {
    f.read_exact(size4)?; // signer-sequence length
    f.read_exact(size4)?; // signer length
    f.read_exact(size4)?; // signed data length
    *offset = offset
        .checked_add(0x4 * 3)
        .ok_or_else(|| anyhow::anyhow!("APK signature offset overflow"))?;

    f.read_exact(size4)?; // digests-sequence length
    let pos = u32::from_le_bytes(*size4); // skip digests
    f.seek(SeekFrom::Current(i64::from(pos)))?;
    *offset = offset
        .checked_add(0x4)
        .and_then(|v| v.checked_add(pos))
        .ok_or_else(|| anyhow::anyhow!("APK signature offset overflow"))?;

    f.read_exact(size4)?; // certificates length
    f.read_exact(size4)?; // certificate length
    *offset = offset
        .checked_add(0x4 * 2)
        .ok_or_else(|| anyhow::anyhow!("APK signature offset overflow"))?;

    let cert_len = u32::from_le_bytes(*size4);
    ensure!(cert_len <= MAX_CERT_LEN, "Certificate too large: {cert_len}");
    let mut cert: Vec<u8> = vec![0; cert_len as usize];
    f.read_exact(&mut cert)?;
    *offset = offset
        .checked_add(cert_len)
        .ok_or_else(|| anyhow::anyhow!("APK signature offset overflow"))?;

    Ok((cert_len, sha256::digest(&cert)))
}
