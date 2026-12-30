param([switch]$Finalize)
$ErrorActionPreference = 'Stop'
$dir = 'build/evidence'
New-Item -ItemType Directory -Path $dir -Force | Out-Null
if ($Finalize) {
    [ordered]@{
        job_status = $env:WEFT_EVIDENCE_STATUS
        non_gating_outcome = $env:WEFT_EVIDENCE_NON_GATING
        recorded_utc = [DateTime]::UtcNow.ToString('o')
    } | ConvertTo-Json | Set-Content -Path "$dir/outcome.json" -Encoding utf8
    if ($env:GITHUB_STEP_SUMMARY) {
        "CI evidence: $env:WEFT_EVIDENCE_STATUS; non-gating: $env:WEFT_EVIDENCE_NON_GATING" |
            Add-Content -Path $env:GITHUB_STEP_SUMMARY
    }
    exit
}
[ordered]@{
    schema_version = 1
    repository = $env:GITHUB_REPOSITORY
    commit = $env:GITHUB_SHA
    ref = $env:GITHUB_REF
    event = $env:GITHUB_EVENT_NAME
    workflow = $env:GITHUB_WORKFLOW
    job = $env:GITHUB_JOB
    run_id = $env:GITHUB_RUN_ID
    run_attempt = $env:GITHUB_RUN_ATTEMPT
    os = $env:RUNNER_OS
    arch = $env:RUNNER_ARCH
    runner_image = $env:ImageOS
    runner_image_version = $env:ImageVersion
    category = $env:WEFT_EVIDENCE_KIND
    variant = $env:WEFT_EVIDENCE_VARIANT
    compiler = $env:WEFT_EVIDENCE_COMPILER
    shared = $env:WEFT_EVIDENCE_SHARED
    recorded_utc = [DateTime]::UtcNow.ToString('o')
} | ConvertTo-Json | Set-Content -Path "$dir/context.json" -Encoding utf8
