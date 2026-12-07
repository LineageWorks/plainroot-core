# Changelog

## 0.12.0 (unreleased)

- Read bounded regular files through an owned directory grant. Keep the
  opened directory anchored across renames and expose the source identity
  from the same descriptor used to read the bytes.
