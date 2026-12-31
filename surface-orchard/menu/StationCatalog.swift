// These are kernel bundle UUIDs, not names supplied by the boot medium.
// Compile this same list into the menu, pre-login helpers and hotspot app.
enum StationCatalog {
    static let earlier = [
        "5C1D314C-276B-3A89-A113-8C0ED5FB4C48",
        "405B7F38-073C-362A-ADEC-1C4A0C2BFF0D",
        "0648BD42-5E21-32AA-9163-AEA7BF60B2A6",
        "42AC5022-7A81-3486-9DA9-3F556B4505A1",
        "94ACD24E-B1CE-348A-9BF6-EF09F62DE9F8",
        "CA614538-801E-3B7E-87E9-8ED405A14E18",
        "0E0AAE45-55CE-35F2-BABA-DD1621FDA0B2",
        "E6588B89-B3F8-34D5-855B-F7B4C521D8CC",
        "C6F78CB2-994A-35D0-8FF4-E202510E9CAA",
        "4593175E-B4B1-352A-AD7B-4B422F1434B3",
        "E6619B61-90E2-39C2-94D1-31B42A53075A",
        "700E9EF6-01B2-3AA3-A767-3E074272B199",
        "FDB2E777-5E82-324C-B676-6380707393E0"
    ]
    static let usbOnly = ["22196E31-DBC7-3180-9713-26D09CC366E6"]
    static let mixed = [
        "37BE3E25-816B-3808-AF92-A9EA56BD05A1",
        "F2FEAD52-0CF1-3EE3-ACCC-C95F1FD9E47F",
        "A1F1E188-2934-3288-B62E-89CEB6D3889A",
        "D4BFC7D2-63C7-3139-8C51-09FAD4492688",
        "BA3098A8-8319-3874-BC23-B4809BE2923B",
        "E10E9A77-F223-307B-A83D-823ED3735CB3",
        "098FF677-E607-3406-8904-F86BB70E5446",
        "5FFDA38E-1B01-303A-A91D-4A6E9227AEB7",
        "F420FFE4-B82C-343D-9007-0AAC004AFFEA",
        "E346F913-8EE7-32D7-A6AB-DFD1F44B761D",
        "19E16EF0-6FDA-36F6-9945-897F61DE573D",
        "321C953B-719A-34B7-A306-CB932673B4A1"
    ]

    static let host = usbOnly + mixed
    static let independent = earlier + host

    static func keys(_ ids: [String]) -> Set<String> {
        Set(ids.map { $0.filter { $0 != "-" }.lowercased() })
    }
}
