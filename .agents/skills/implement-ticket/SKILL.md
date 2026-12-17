---
name: implement-ticket
description: Take a Jira ticket (for example CAM-12) from description to a draft pull request in this repository. Use when asked to do, implement, fix or pick up a ticket.
---

# Ticket to pull request

1. **Read the ticket** with the Atlassian tools: description, acceptance criteria, comments.
   Check that you can say what should change and how to prove it. If not, write your questions as a comment
   on the ticket and stop.
2. **Prepare.** If `make lint` reports missing tools or `git config core.hooksPath` is empty, run
   `make install githooks`. Then
   `git fetch origin main && git switch -c <type>/<KEY>-<short-name> origin/main`
   with type `fix`, `feat`, `test`, `refactor` or `docs`.
3. **Test first.** Follow the `write-tests` skill. Run the new test and see it fail for the right reason.
4. **Change the code**, as little as possible.
5. **Check.** `git add` new files, then run `make format` and `make check`. If a gate fails, follow the
   `fix-gates` skill.
6. **Commit and push.** `git commit -m "<type>: <what changed> (<KEY>)"`, then
   `git push -u origin <branch>`. The push runs `make check` again.
7. **Open a draft pull request in this fork.** Without `--repo`, gh would send it to the original author:

   ```bash
   gh pr create --repo <owner/name from `git remote get-url origin`> --base main --draft \
     --title "<type>: <what changed> (<KEY>)" --body "<body>"
   ```

   Body: what changed and why, how it was tested, risks or open questions, and a link to the ticket.
8. **Wait for CI** with `gh pr checks <number> --watch`. Fix failures on the same branch. When everything is
   green, run `gh pr ready <number>`.
9. **Report back.** Comment on the ticket with the pull request link and one sentence on the result. Change
   the ticket status only if you were asked to.

Never merge. Review and merge belong to a human.
