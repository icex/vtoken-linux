# Security

## Reporting a hole

Please [report it privately](https://github.com/icex/vtoken-linux/security/advisories/new),
not as an issue: then nobody can use it before there is a new version. You need an account
on GitHub. Never send passwords, codes, tokens or documents that belong to somebody, and
look through a log before you attach it.

This is a personal project. I answer as soon as I can, but promise no date.

If the hole is in webSIGN or in the original app, tell certSIGN and not me. I have no
connection with them.

## Which versions get corrections

Only the newest release. The packages have their own copies of libraries such as Qt and
Poppler, so their holes are corrected in the same way. The README says how to
[hear of new versions](README.md#new-versions) and how to
[check a file](README.md#is-it-the-right-file).

## What vTOKEN can protect you from, and what not

- The private key never leaves certSIGN's servers. Every signature takes a code from you.
- Any program that runs as you can ask for a signature, and could also imitate or read
  vTOKEN's windows. So only enter a code for something that you have just done.
- Websites, other users of the computer and other computers cannot reach the signing page.
- A PDF that does not look the same everywhere, or that cannot be shown completely, is not
  signed. This is checked with care, but not proven for every document in the world. The
  program that reads the PDF is separate from the one that has your session, but not
  confined.

[docs/design.md](docs/design.md) has the details.
