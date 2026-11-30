# Refresh the historical teaching sample. Requires PowerShell 7 and internet.
param(
    [datetime]$Start = '2024-10-01',
    [datetime]$EndExclusive = '2024-11-30',
    [string]$Output = 'downloaded-quotes.csv'
)
$ErrorActionPreference = 'Stop'
if ($EndExclusive -le $Start) { throw 'EndExclusive must follow Start.' }
function Get-UnixDay([datetime]$Value) {
    return ([datetimeoffset]::new([datetime]::SpecifyKind($Value.Date, 'Utc'))).ToUnixTimeSeconds()
}
$first = Get-UnixDay $Start
$last = Get-UnixDay $EndExclusive
$rows = foreach ($stock in @(@('US','AAPL','USD'), @('US','NVDA','USD'), @('CN','688981.SS','CNY'))) {
    $market,$symbol,$currency = $stock
    $url = "https://query1.finance.yahoo.com/v8/finance/chart/${symbol}?period1=$first&period2=$last&interval=1d"
    $response = Invoke-RestMethod -Uri $url -Headers @{'User-Agent'='Mozilla/5.0'} -TimeoutSec 30
    $series = $response.chart.result[0]
    if ($series.meta.symbol -ne $symbol -or $series.meta.currency -ne $currency -or !$series.timestamp) {
        throw "Unexpected response for $symbol"
    }
    $quote = $series.indicators.quote[0]
    $count = 0
    for ($i=0; $i -lt $series.timestamp.Count; $i++) {
        $values = @($quote.open[$i],$quote.high[$i],$quote.low[$i],$quote.close[$i],$quote.volume[$i])
        if ($values -contains $null) { continue }
        # Regular sessions on these US and Shanghai exchanges share the UTC calendar date.
        $date = [datetimeoffset]::FromUnixTimeSeconds($series.timestamp[$i]).UtcDateTime.ToString('yyyy-MM-dd')
        $ohlc = foreach ($value in $values[0..3]) {
            ([double]$value).ToString('0.0000',[cultureinfo]::InvariantCulture)
        }
        (@($market,$symbol,$date) + $ohlc + @([string][long]$values[4])) -join ','
        $count++
    }
    if ($count -eq 0) { throw "No complete rows for $symbol" }
}
$destination = [IO.Path]::GetFullPath($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output))
[IO.File]::WriteAllLines($destination, [string[]](@('market,symbol,date,open,high,low,close,volume')+$rows), [Text.UTF8Encoding]::new($false))
Write-Host "Saved $($rows.Count) daily records to $destination"
