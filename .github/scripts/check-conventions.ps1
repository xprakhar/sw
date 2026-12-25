param(
  [Parameter(Mandatory)][string]$BaseBranch,
  [Parameter(Mandatory)][string]$HeadBranch,
  [Parameter(Mandatory)][string]$BaseCommit,
  [Parameter(Mandatory)][string]$HeadCommit
)

$ErrorActionPreference = 'Stop'
$failed = $false
$branchPattern = '^' + [regex]::Escape($BaseBranch) + '\.[1-9][0-9]*$'
if ($HeadBranch -cnotmatch $branchPattern) {
  Write-Output "Branch '$HeadBranch' must be named '$BaseBranch.<issue-number>'."
  $failed = $true
}

$commits = @(git rev-list "$BaseCommit..$HeadCommit" --)
if ($LASTEXITCODE -ne 0) {
  throw 'Could not determine the commits introduced by this pull request.'
}

foreach ($commit in $commits) {
  $message = @(git show --no-patch --format=%B $commit --)
  if ($LASTEXITCODE -ne 0) {
    throw "Could not read the message for $commit."
  }

  if ($message.Count -lt 3 -or
      $message[0] -notmatch '^\[[^\[\]\s](?:[^\[\]]*[^\[\]\s])?\] \S(?:.*\S)?$' -or
      $message[1] -ne '' -or
      -not ($message[2..($message.Count - 1)] -match '\S')) {
    Write-Output "$commit must use '[Component] Title', a blank line, and a short description."
    $failed = $true
  }
}

if ($failed) {
  exit 1
}
